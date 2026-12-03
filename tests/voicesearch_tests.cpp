//! v2.16: the voice-search engine's plumbing, without any speech
//! recognition: the WAV chunk walker (extra chunks, stereo downmix),
//! the transcript normalization rule, and the clean failure paths a
//! fresh machine hits before its first model download.  The ASR itself
//! is verified with real speech in a manual session (docs/DEMO.md) -
//! CI never downloads a model.
#include <QDataStream>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtEndian>
#include <QtTest>

#include "voicesearchengine.h"

namespace {

//! Builds a well-formed 16-bit PCM WAV from raw samples.
QByteArray makeWav(const QByteArray &pcm16, int rate, int channels)
{
    QByteArray out;
    QDataStream stream(&out, QIODevice::WriteOnly);
    stream.setByteOrder(QDataStream::LittleEndian);
    const quint32 dataBytes = quint32(pcm16.size());
    stream.writeRawData("RIFF", 4);
    stream << quint32(36 + dataBytes);
    stream.writeRawData("WAVE", 4);
    stream.writeRawData("fmt ", 4);
    stream << quint32(16) << quint16(1) << quint16(channels);
    stream << quint32(rate) << quint32(rate * channels * 2) << quint16(channels * 2) << quint16(16);
    stream.writeRawData("data", 4);
    stream << dataBytes;
    stream.writeRawData(pcm16.constData(), pcm16.size());
    return out;
}

} // namespace

class VoiceSearchTests : public QObject
{
    Q_OBJECT

private slots:
    //! The transcript -> search-needle rule: punctuation, quotes and the
    //! ZWNJ/RLM control marks go, inner text survives untouched.
    void normalizeQueryStripsNoise()
    {
        QCOMPARE(VoiceSearchEngine::normalizeQuery(QStringLiteral("  «پیت\u200cزا»!  ")),
                 QStringLiteral("پیتزا"));
        QCOMPARE(VoiceSearchEngine::normalizeQuery(QStringLiteral("\"Kebab.\"")),
                 QStringLiteral("Kebab"));
        QCOMPARE(VoiceSearchEngine::normalizeQuery(QStringLiteral("،،")), QString());
        QCOMPARE(VoiceSearchEngine::normalizeQuery(QString()), QString());
    }

    //! The closed-vocabulary snap: a transcript the menu contains passes
    //! through, a one-letter miss snaps to the closest menu word, and
    //! anything unrelated stays raw - the search field never lies about
    //! what it heard.
    void snapToVocabularyCorrectsNearMisses()
    {
        const QStringList menu = {
            QStringLiteral("پیتزا پپرونی"),
            QStringLiteral("پیتزا مخصوص پاردیس"),
            QStringLiteral("چلوکباب کوبیده"),
            QStringLiteral("برگر بام"),
        };

        // A transcript that is already inside a dish name is untouched.
        QCOMPARE(VoiceSearchEngine::snapToVocabulary(QStringLiteral("پیتزا"), menu),
                 QStringLiteral("پیتزا"));
        QCOMPARE(VoiceSearchEngine::snapToVocabulary(QStringLiteral("پیتزا مخصوص پاردیس"), menu),
                 QStringLiteral("پیتزا مخصوص پاردیس"));

        // The tiny model's classic one-letter Persian miss: فیتزا -> پیتزا
        // (distance 1 against the "پیتزا..." dish words).
        QCOMPARE(VoiceSearchEngine::snapToVocabulary(QStringLiteral("فیتزا"), menu),
                 QStringLiteral("پیتزا"));

        // Two-letter miss on a long word is still within tolerance.
        QCOMPARE(VoiceSearchEngine::snapToVocabulary(QStringLiteral("کوبیدنه"), menu),
                 QStringLiteral("کوبیده"));

        // Unrelated speech stays raw - no wild snapping.
        QCOMPARE(VoiceSearchEngine::snapToVocabulary(QStringLiteral("هوا سرد است"), menu),
                 QStringLiteral("هوا سرد است"));

        // Short words snap only within one edit.
        QCOMPARE(VoiceSearchEngine::snapToVocabulary(QStringLiteral("برگرم"), menu),
                 QStringLiteral("برگر"));
        QCOMPARE(VoiceSearchEngine::snapToVocabulary(QStringLiteral("چیزبرگر"), menu),
                 QStringLiteral("چیزبرگر"));

        // No vocabulary (no database on this machine) - pass-through.
        QCOMPARE(VoiceSearchEngine::snapToVocabulary(QStringLiteral("پیتزا"), QStringList()),
                 QStringLiteral("پیتزا"));
    }

    //! The chunk walker reads fmt/data wherever they sit in the file -
    //! recorders and TTS services prepend LIST/fact chunks freely.
    void wavReaderWalksChunks()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QByteArray pcm;
        pcm.resize(8); // four mono samples
        auto *samples = reinterpret_cast<qint16 *>(pcm.data());
        samples[0] = 1;
        samples[1] = -2;
        samples[2] = 3;
        samples[3] = -4;

        QByteArray wav = makeWav(pcm, 16000, 1);
        // Splice a LIST chunk between "WAVE" and "fmt " - exactly what
        // several TTS services emit.  Size 4 in little-endian, payload
        // "INFO": the walker must skip it and still find fmt + data.
        QByteArray list = QByteArrayLiteral("LIST") + QByteArrayLiteral("\x04\x00\x00\x00") +
                          QByteArrayLiteral("INFO");
        wav.insert(12, list);

        const QString path = dir.filePath(QStringLiteral("chunked.wav"));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(wav);
        file.close();

        int rate = 0;
        QString error;
        const QByteArray decoded = VoiceSearchEngine::readWavPcm16Mono(path, &rate, &error);
        QVERIFY(error.isEmpty());
        QCOMPARE(rate, 16000);
        QCOMPARE(decoded.size(), pcm.size());
        QCOMPARE(decoded, pcm);
    }

    //! Stereo input lands as the first channel only - the search query
    //! never needed the second microphone.
    void stereoWavDownmixesToMono()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QByteArray pcm;
        pcm.resize(16); // four stereo frames
        auto *frames = reinterpret_cast<qint16 *>(pcm.data());
        frames[0] = 100;
        frames[1] = -100; // right channel of frame 0
        frames[2] = 200;
        frames[3] = -200;
        frames[4] = 300;
        frames[5] = -300;
        frames[6] = 400;
        frames[7] = -400;

        const QString path = dir.filePath(QStringLiteral("stereo.wav"));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(makeWav(pcm, 16000, 2));
        file.close();

        int rate = 0;
        QString error;
        const QByteArray decoded = VoiceSearchEngine::readWavPcm16Mono(path, &rate, &error);
        QVERIFY(error.isEmpty());
        QCOMPARE(rate, 16000);
        QCOMPARE(decoded.size(), 8); // four mono samples
        const QByteArray expected("\x64\x00\xc8\x00\x2c\x01\x90\x01", 8);
        QCOMPARE(decoded, expected);
    }

    //! Garbage in, one clear failure out - never a crash, never silence.
    void transcribeFileRejectsMalformedWav()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("broken.wav"));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("not a wav at all");
        file.close();

        VoiceSearchEngine &engine = VoiceSearchEngine::instance();
        QSignalSpy failedSpy(&engine, &VoiceSearchEngine::failed);
        QSignalSpy textSpy(&engine, &VoiceSearchEngine::transcribed);
        engine.transcribeFile(path);
        QCOMPARE(failedSpy.count(), 1);
        QCOMPARE(textSpy.count(), 0);
        QVERIFY(!failedSpy.first().first().toString().isEmpty());
    }

    //! Before the model lands, transcription fails with the
    //! install-model message instead of a whisper stack trace.
    //! (Skipped on machines where a model is already installed - the
    //! engine is doing its real job there.)
    void transcribeWithoutModelFailsCleanly()
    {
        VoiceSearchEngine &engine = VoiceSearchEngine::instance();
        if (engine.modelInstalled())
            QSKIP(QString("a whisper model is installed at %1 - the "
                          "hermetic path is covered on CI")
                      .arg(engine.modelPath())
                      .toUtf8());

        QSignalSpy failedSpy(&engine, &VoiceSearchEngine::failed);
        engine.transcribe(QByteArray(1600, char(0)), 16000);
        QVERIFY(failedSpy.wait(10000)); // the job runs on the thread pool
        QCOMPARE(failedSpy.count(), 1);
        QVERIFY(failedSpy.first().first().toString().contains(QStringLiteral("مدل")));
    }
};

QTEST_GUILESS_MAIN(VoiceSearchTests)
#include "voicesearch_tests.moc"
