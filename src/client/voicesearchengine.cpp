#ifdef IUT_HAVE_VOICE_SEARCH

#include "voicesearchengine.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QThread>
#include <QThreadPool>
#include <QtEndian>
#include <QtMath>

#include <cmath>
#include <limits>
#include <vector>

#include <whisper.h>

namespace {

//! The sample rate whisper models are trained on.
constexpr int kWhisperSampleRate = 16000;

//! whisper wants 16 kHz; anything else is linearly resampled.  Short
//! voice-search phrases make the naive kernel perfectly adequate and
//! keeps the engine dependency-free.
QByteArray resamplePcm16(const QByteArray &input, int fromRate)
{
    if (fromRate == kWhisperSampleRate || input.isEmpty() || fromRate <= 0)
        return input;

    const auto *src = reinterpret_cast<const qint16 *>(input.constData());
    const qsizetype srcCount = input.size() / qsizetype(sizeof(qint16));
    if (srcCount < 2)
        return QByteArray();

    const qsizetype dstCount =
        qsizetype(qreal(srcCount) * qreal(kWhisperSampleRate) / qreal(fromRate));
    QByteArray out;
    out.resize(int(dstCount * sizeof(qint16)));
    auto *dst = reinterpret_cast<qint16 *>(out.data());

    const qreal step = qreal(fromRate) / qreal(kWhisperSampleRate);
    for (qsizetype i = 0; i < dstCount; ++i) {
        const qreal pos = qreal(i) * step;
        const qsizetype i0 = qMin<qsizetype>(int(qFloor(pos)), int(srcCount - 1));
        const qsizetype i1 = qMin<qsizetype>(i0 + 1, srcCount - 1);
        const qreal frac = pos - qreal(i0);
        const qreal value = qreal(src[i0]) * (1.0 - frac) + qreal(src[i1]) * frac;
        dst[i] = qint16(qBound(-32768.0, value, 32767.0));
    }
    return out;
}

//! s16le -> the float samples whisper_full() consumes.
std::vector<float> pcm16ToFloat(const QByteArray &pcm)
{
    const auto *src = reinterpret_cast<const qint16 *>(pcm.constData());
    const qsizetype count = pcm.size() / qsizetype(sizeof(qint16));
    std::vector<float> samples;
    samples.reserve(size_t(count));
    for (qsizetype i = 0; i < count; ++i)
        samples.push_back(float(src[i]) / 32768.0f);
    return samples;
}

//! whisper logs to stdout by default; route them through qDebug so the
//! console stays on the product's own reporting.
void whisperLogCallback(ggml_log_level level, const char *text, void * /*user*/)
{
    qDebug().noquote() << "[whisper]" << level << QString::fromUtf8(text).trimmed();
}

} // namespace

void VoiceSearchEngine::WhisperContextDeleter::operator()(whisper_context *ctx) const noexcept
{
    if (ctx)
        whisper_free(ctx);
}

VoiceSearchEngine &VoiceSearchEngine::instance()
{
    static VoiceSearchEngine engine;
    return engine;
}

VoiceSearchEngine::VoiceSearchEngine() : QObject(nullptr)
{
    whisper_log_set(whisperLogCallback, nullptr);
    m_network = new QNetworkAccessManager(this);
}

VoiceSearchEngine::~VoiceSearchEngine()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_ctx.reset();
}

QString VoiceSearchEngine::defaultModelPath()
{
    QDir dir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation));
    return dir.filePath(QStringLiteral("models/ggml-tiny.bin"));
}

QUrl VoiceSearchEngine::defaultModelUrl()
{
    return QUrl(
        QStringLiteral("https://huggingface.co/ggerganov/whisper.cpp/resolve/main/ggml-tiny.bin"));
}

QString VoiceSearchEngine::defaultModelSizeHint()
{
    return QStringLiteral("~75 MiB");
}

QString VoiceSearchEngine::resolveModelPath() const
{
    const QString custom = QSettings().value(QStringLiteral("voice/modelPath")).toString();
    if (!custom.isEmpty() && QFileInfo::exists(custom))
        return custom;
    const QString managed = defaultModelPath();
    return QFileInfo::exists(managed) ? managed : QString();
}

bool VoiceSearchEngine::modelInstalled() const
{
    return !resolveModelPath().isEmpty();
}

QString VoiceSearchEngine::modelPath() const
{
    return resolveModelPath();
}

void VoiceSearchEngine::setModelPath(const QString &path)
{
    if (path.isEmpty())
        QSettings().remove(QStringLiteral("voice/modelPath"));
    else
        QSettings().setValue(QStringLiteral("voice/modelPath"), path);
    // The next transcription reloads whichever file the user chose.
    std::lock_guard<std::mutex> lock(m_mutex);
    m_ctx.reset();
    m_loadedModelPath.clear();
}

void VoiceSearchEngine::setVocabulary(const QStringList &names)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_vocabulary = names;
}

bool VoiceSearchEngine::downloading() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_reply != nullptr;
}

void VoiceSearchEngine::downloadModel()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_reply)
        return; // one download at a time; the dialog drives the UI

    QNetworkRequest request(defaultModelUrl());
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setTransferTimeout(120 * 1000);

    m_reply = m_network->get(request);
    QNetworkReply *reply = m_reply;
    // The manager lives on the GUI thread, so these emissions and the
    // finished() handler below all run there - no cross-thread care.
    connect(reply, &QNetworkReply::downloadProgress, this, [this](qint64 received, qint64 total) {
        emit downloadProgress(received, total > 0 ? total : qint64(77 * 1024 * 1024));
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        reply->deleteLater();
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_reply = nullptr;
        }
        if (reply->error() != QNetworkReply::NoError) {
            emit modelFailed(reply->errorString());
            return;
        }
        const QByteArray payload = reply->readAll();
        // A truncated model loads forever and then fails confusingly;
        // reject anything below the smallest real whisper model here,
        // while the error message can still name the cause.
        if (payload.size() < 10 * 1024 * 1024) {
            emit modelFailed(QStringLiteral("دانلود ناقص بود (%1 کیلوبایت). دوباره تلاش کنید.")
                                 .arg(payload.size() / 1024));
            return;
        }
        QSaveFile file(defaultModelPath());
        QDir().mkpath(QFileInfo(defaultModelPath()).absolutePath());
        if (!file.open(QIODevice::WriteOnly)) {
            emit modelFailed(file.errorString());
            return;
        }
        file.write(payload);
        if (!file.commit()) {
            emit modelFailed(file.errorString());
            return;
        }
        emit modelReady();
    });
}

void VoiceSearchEngine::cancelDownload()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_reply)
        m_reply->abort(); // finished() fires and clears the state
}

//! Caller must hold m_mutex.  Reuses the cached context when the model
//! on disk did not change, otherwise (re)loads it - the tiny model is
//! a fraction of a second from page cache, and keeping it warm keeps
//! every later "one phrase -> one search" round instant.
whisper_context *VoiceSearchEngine::ensureContextLocked(QString *error)
{
    const QString path = resolveModelPath();
    if (path.isEmpty()) {
        if (error)
            *error = QStringLiteral("مدل تشخیص گفتار نصب نیست - ابتدا مدل را دانلود کنید.");
        return nullptr;
    }
    if (m_ctx && m_loadedModelPath == path)
        return m_ctx.get();

    whisper_context_params cparams = whisper_context_default_params();
    cparams.use_gpu = true; // falls back to CPU when no backend exists
    cparams.flash_attn = false;

    m_ctx.reset(whisper_init_from_file_with_params(path.toUtf8().constData(), cparams));
    if (!m_ctx) {
        m_loadedModelPath.clear();
        if (error)
            *error = QStringLiteral("مدل «%1» بارگذاری نشد - فایل خراب است؟").arg(path);
        return nullptr;
    }
    m_loadedModelPath = path;
    return m_ctx.get();
}

QString VoiceSearchEngine::normalizeQuery(const QString &transcript)
{
    QString clean = transcript;
    clean.remove(QChar(0x200C)); // ZWNJ
    clean.remove(QChar(0x200F)); // RLM
    clean.remove(QChar(0x200E)); // LRM
    clean = clean.simplified();
    static const QRegularExpression punctuation(
        QStringLiteral("[\\x{060C}.,!?:؛،\"'\\x{AB}\\x{BB}]"));
    clean.remove(punctuation);
    return clean.trimmed();
}

namespace {

//! Classic two-row Levenshtein distance; transcripts and menu words are
//! a few code points long, so no matrix optimisation is warranted.
int editDistance(const QString &a, const QString &b)
{
    const qsizetype m = a.size(), n = b.size();
    QVector<int> prev(n + 1), curr(n + 1);
    for (qsizetype j = 0; j <= n; ++j)
        prev[j] = int(j);
    for (qsizetype i = 1; i <= m; ++i) {
        curr[0] = int(i);
        for (qsizetype j = 1; j <= n; ++j) {
            const int substitute = prev[j - 1] + (a[i - 1] == b[j - 1] ? 0 : 1);
            curr[j] = std::min({prev[j] + 1, curr[j - 1] + 1, substitute});
        }
        std::swap(prev, curr);
    }
    return prev[n];
}

} // namespace

QString VoiceSearchEngine::snapToVocabulary(const QString &transcript,
                                            const QStringList &vocabulary)
{
    if (transcript.isEmpty() || vocabulary.isEmpty())
        return transcript;

    // The menu already heard: any containment (the transcript inside a
    // dish name or a dish word inside the transcript) is a pass-through,
    // because the LIKE search handles substrings natively.
    for (const QString &entry : vocabulary) {
        if (entry.contains(transcript, Qt::CaseInsensitive) ||
            transcript.contains(entry, Qt::CaseInsensitive))
            return transcript;
    }

    // Near miss: compare against every word of every entry ("پیتزا
    // مخصوص پاردیس" contributes "پیتزا" too) and snap when the distance
    // is small relative to the word - the tiny models miss by one
    // letter (فیتزا) far more often than they miss by three.
    QString best;
    int bestDistance = std::numeric_limits<int>::max();
    for (const QString &entry : vocabulary) {
        for (const QString &word : entry.simplified().split(QChar(' '), Qt::SkipEmptyParts)) {
            const int distance = editDistance(transcript, word);
            if (distance < bestDistance) {
                bestDistance = distance;
                best = word;
            }
        }
    }
    const int tolerance = transcript.size() >= 5 ? 2 : 1;
    return bestDistance <= tolerance ? best : transcript;
}

QByteArray VoiceSearchEngine::readWavPcm16Mono(const QString &path, int *sampleRate, QString *error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error)
            *error = QStringLiteral("فایل صوتی باز نشد: %1").arg(file.errorString());
        return {};
    }

    const QByteArray blob = file.readAll();
    if (blob.size() < 44 || !blob.startsWith(QByteArrayLiteral("RIFF"))) {
        if (error)
            *error = QStringLiteral("فرمت WAV پشتیبانی نمی‌شود.");
        return {};
    }

    // Walk the chunks instead of trusting fixed offsets - TTS services
    // and recorders emit any of LIST/fact before data.
    int rate = 0, channels = 0, bits = 0;
    qsizetype dataOffset = -1, dataSize = 0;
    qsizetype pos = 12; // after RIFF size + "WAVE"
    while (pos + 8 <= blob.size()) {
        const QByteArray id = blob.mid(pos, 4);
        const quint32 size =
            qFromLittleEndian<quint32>(reinterpret_cast<const uchar *>(blob.constData() + pos + 4));
        if (id == QByteArrayLiteral("fmt ")) {
            channels = qFromLittleEndian<quint16>(
                reinterpret_cast<const uchar *>(blob.constData() + pos + 10));
            rate = qFromLittleEndian<quint32>(
                reinterpret_cast<const uchar *>(blob.constData() + pos + 12));
            bits = qFromLittleEndian<quint16>(
                reinterpret_cast<const uchar *>(blob.constData() + pos + 22));
        } else if (id == QByteArrayLiteral("data")) {
            dataOffset = pos + 8;
            dataSize = qMin<qsizetype>(qsizetype(size), blob.size() - dataOffset);
        }
        pos += 8 + qsizetype(size) + (size % 2); // chunks are word-aligned
    }

    if (dataOffset < 0 || bits != 16 || channels < 1) {
        if (error)
            *error = QStringLiteral("فایل WAV باید ۱۶ بیتی باشد.");
        return {};
    }

    QByteArray pcm = blob.mid(dataOffset, dataSize);
    if (channels > 1) {
        // Keep the first channel only - a mono search query never
        // benefits from a stereo tail.
        const int frameBytes = 2 * channels;
        QByteArray mono;
        mono.reserve(pcm.size() / channels);
        for (qsizetype i = 0; i + frameBytes <= pcm.size(); i += frameBytes)
            mono.append(pcm.constData() + i, 2);
        pcm = mono;
    }
    if (sampleRate)
        *sampleRate = rate;
    return pcm;
}

void VoiceSearchEngine::transcribeFile(const QString &wavPath)
{
    int rate = 0;
    QString error;
    const QByteArray pcm = readWavPcm16Mono(wavPath, &rate, &error);
    if (pcm.isEmpty()) {
        emit failed(error.isEmpty() ? QStringLiteral("فایل صوتی خوانده نشد.") : error);
        return;
    }
    transcribe(pcm, rate);
}

void VoiceSearchEngine::transcribe(const QByteArray &pcm, int sampleRate)
{
    const QByteArray resampled = resamplePcm16(pcm, sampleRate);
    if (resampled.isEmpty()) {
        emit failed(QStringLiteral("صدایی برای تشخیص ثبت نشد."));
        return;
    }

    // The singleton lives for the whole process, so capturing `this` in
    // a pool job is safe; the QPointer lets a job bail out when the
    // engine is already being torn down at process exit.
    QPointer<VoiceSearchEngine> guard(this);
    QThreadPool::globalInstance()->start([this, guard, resampled]() {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (!guard)
            return;

        QString error;
        if (!ensureContextLocked(&error)) {
            emit failed(error);
            return;
        }

        const std::vector<float> samples = pcm16ToFloat(resampled);
        whisper_full_params params = whisper_full_default_params(WHISPER_SAMPLING_GREEDY);
        params.n_threads = qBound(1, QThread::idealThreadCount() / 2, 4);
        params.translate = false;
        params.no_context = true;
        params.print_progress = false;
        params.print_special = false;
        params.print_realtime = false;

        // The QByteArrays must outlive whisper_full(): the params struct
        // keeps const char* views, not copies.
        const QByteArray languageBytes =
            QSettings()
                .value(QStringLiteral("voice/language"), QStringLiteral("auto"))
                .toString()
                .toUtf8();
        params.language = languageBytes.constData();

        // The menu is the vocabulary: biasing the decoder with the dish
        // and kitchen names is what turns open-domain ASR into a food
        // search that hears the word that is on the menu.
        QString prompt = m_vocabulary.join(QStringLiteral(", "));
        if (prompt.size() > 400)
            prompt.truncate(400); // stay well below the 448-token window
        const QByteArray promptBytes = prompt.toUtf8();
        params.initial_prompt = promptBytes.constData();

        if (whisper_full(m_ctx.get(), params, samples.data(), int(samples.size())) != 0) {
            emit failed(QStringLiteral("تشخیص گفتار ناموفق بود."));
            return;
        }

        QStringList segments;
        const int count = whisper_full_n_segments(m_ctx.get());
        for (int i = 0; i < count; ++i)
            segments << QString::fromUtf8(whisper_full_get_segment_text(m_ctx.get(), i));

        // Close the loop with the menu: the transcript is normalized,
        // then snapped toward the closest dish/kitchen word when the
        // model was only a letter or two off (the search field shows
        // what will actually be searched - raw text when nothing is
        // close enough).
        QString text = normalizeQuery(segments.join(QChar(' ')));
        text = snapToVocabulary(text, m_vocabulary);
        if (text.isEmpty())
            emit failed(QStringLiteral(
                "گفتاری تشخیص داده نشد - دوباره و واضح‌تر بگویید."));
        else
            emit transcribed(text);
    });
}

#endif // IUT_HAVE_VOICE_SEARCH
