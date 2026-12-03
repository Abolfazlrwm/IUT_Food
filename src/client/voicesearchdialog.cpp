#ifdef IUT_HAVE_VOICE_SEARCH

#include "voicesearchdialog.h"
#include "voicesearchengine.h"

#include <QAudioDevice>
#include <QAudioSource>
#include <QCloseEvent>
#include <QFileInfo>
#include <QFileDialog>
#include <QIODevice>
#include <QLabel>
#include <QMediaDevices>
#include <QProgressBar>
#include <QPushButton>
#include <QSize>
#include <QTimer>
#include <QVBoxLayout>

#include "thememanager.h"

namespace {
//! Kitchen phrases are one dish name long; ten seconds is a generous
//! ceiling that also keeps the transcription instant.
constexpr int kMaxRecordMs = 10 * 1000;
} // namespace

VoiceSearchDialog::VoiceSearchDialog(QWidget *parent) : QDialog(parent)
{
    setWindowTitle(QStringLiteral("جست‌وجوی صوتی آشپزخانه"));
    setLayoutDirection(Qt::RightToLeft);
    setModal(true);
    setMinimumWidth(380);

    auto *layout = new QVBoxLayout(this);
    layout->setSpacing(12);

    m_title = new QLabel(
        QStringLiteral(
            "غذا را نام ببرید - جست‌وجو خودش انجام می‌شود"),
        this);
    m_title->setStyleSheet(QStringLiteral("font-weight: bold;"));
    m_title->setWordWrap(true);
    layout->addWidget(m_title);

    m_modelHint = new QLabel(this);
    m_modelHint->setWordWrap(true);
    layout->addWidget(m_modelHint);

    m_downloadBar = new QProgressBar(this);
    m_downloadBar->setRange(0, 100);
    m_downloadBar->setVisible(false);
    layout->addWidget(m_downloadBar);

    auto *modelRow = new QHBoxLayout();
    m_downloadButton = new QPushButton(this);
    m_pickModelButton = new QPushButton(QStringLiteral("انتخاب فایل مدل…"), this);
    m_pickModelButton->setToolTip(QStringLiteral(
        "اگر مدل را از قبل دارید، مستقیم همین‌جا معرفی کنید - بدون اینترنت"));
    modelRow->addWidget(m_downloadButton);
    modelRow->addWidget(m_pickModelButton);
    modelRow->addStretch();
    layout->addLayout(modelRow);

    m_status = new QLabel(this);
    m_status->setAlignment(Qt::AlignCenter);
    layout->addWidget(m_status);

    m_transcript = new QLabel(this);
    m_transcript->setAlignment(Qt::AlignCenter);
    m_transcript->setWordWrap(true);
    m_transcript->setStyleSheet(QStringLiteral("font-weight: bold;"));
    layout->addWidget(m_transcript);

    m_micButton = new QPushButton(this);
    m_micButton->setIcon(QIcon(QStringLiteral(":/icons/mic.png")));
    m_micButton->setIconSize(QSize(28, 28));
    m_micButton->setMinimumHeight(52);
    layout->addWidget(m_micButton);

    auto *buttonRow = new QHBoxLayout();
    m_acceptButton = new QPushButton(QStringLiteral("ثبت در جست‌وجو"), this);
    m_acceptButton->setDefault(true);
    m_retryButton = new QPushButton(QStringLiteral("ضبط دوباره"), this);
    auto *closeButton = new QPushButton(QStringLiteral("بستن"), this);
    buttonRow->addWidget(m_acceptButton, 1);
    buttonRow->addWidget(m_retryButton, 1);
    buttonRow->addWidget(closeButton, 1);
    layout->addLayout(buttonRow);

    m_elapsedTimer = new QTimer(this);
    m_elapsedTimer->setInterval(200);
    connect(m_elapsedTimer, &QTimer::timeout, this, [this]() {
        const int seconds = int(m_recordClock.elapsed() / 1000);
        m_status->setText(QStringLiteral("در حال ضبط… %1 ثانیه (حداکثر ۱۰)").arg(seconds));
        if (m_recordClock.elapsed() >= kMaxRecordMs)
            stopRecordingAndTranscribe();
    });

    VoiceSearchEngine &engine = VoiceSearchEngine::instance();
    connect(&engine, &VoiceSearchEngine::downloadProgress, this,
            [this](qint64 received, qint64 total) {
                m_downloadBar->setMaximum(int(qMax<qint64>(total, 1)));
                m_downloadBar->setValue(int(received));
            });
    connect(&engine, &VoiceSearchEngine::modelReady, this, [this]() { applyState(State::Idle); });
    connect(&engine, &VoiceSearchEngine::modelFailed, this, [this](const QString &message) {
        applyState(State::NoModel);
        m_status->setText(message);
    });
    connect(&engine, &VoiceSearchEngine::transcribed, this, [this](const QString &text) {
        m_text = text;
        m_transcript->setText(QStringLiteral("«%1»").arg(text));
        applyState(State::Done);
    });
    connect(&engine, &VoiceSearchEngine::failed, this, [this](const QString &message) {
        applyState(State::Idle);
        m_status->setText(message);
    });

    connect(m_downloadButton, &QPushButton::clicked, this, [this]() {
        VoiceSearchEngine &engine = VoiceSearchEngine::instance();
        if (engine.downloading()) {
            engine.cancelDownload();
            applyState(engine.modelInstalled() ? State::Idle : State::NoModel);
        } else {
            applyState(State::Downloading);
            engine.downloadModel();
        }
    });
    connect(m_pickModelButton, &QPushButton::clicked, this, &VoiceSearchDialog::pickModelFile);
    connect(m_micButton, &QPushButton::clicked, this, [this]() {
        if (m_state == State::Recording)
            stopRecordingAndTranscribe();
        else
            startRecording();
    });
    connect(m_acceptButton, &QPushButton::clicked, this, &QDialog::accept);
    connect(m_retryButton, &QPushButton::clicked, this, &VoiceSearchDialog::resetTranscript);
    connect(closeButton, &QPushButton::clicked, this, &VoiceSearchDialog::close);

    applyState(engine.modelInstalled() ? State::Idle : State::NoModel);
}

VoiceSearchDialog::~VoiceSearchDialog()
{
    if (m_source)
        m_source->stop();
}

void VoiceSearchDialog::applyState(State state)
{
    m_state = state;
    const bool hasModel = VoiceSearchEngine::instance().modelInstalled();

    m_modelHint->setVisible(!hasModel || state == State::Downloading || state == State::NoModel);
    m_downloadBar->setVisible(state == State::Downloading);
    m_downloadButton->setVisible(!hasModel);
    m_pickModelButton->setVisible(!hasModel);
    m_micButton->setEnabled(
        hasModel && (state == State::Idle || state == State::Recording || state == State::Done));
    m_acceptButton->setEnabled(state == State::Done && !m_text.isEmpty());
    m_retryButton->setEnabled(state == State::Done || state == State::Idle ||
                              state == State::Recording);
    m_retryButton->setVisible(state == State::Done || state == State::Idle);

    if (state == State::NoModel) {
        m_status->setText(QStringLiteral("مدل تشخیص گفتار هنوز نصب نیست."));
        m_modelHint->setText(
            QStringLiteral(
                "یک‌بار برای همیشه: مدل %1 مگابایتی whisper دانلود می‌شود و "
                "روی همین دستگاه می‌ماند؛ هیچ صدایی از دستگاه خارج نمی‌شود.")
                .arg(VoiceSearchEngine::defaultModelSizeHint()));
        m_downloadButton->setText(QStringLiteral("دانلود مدل"));
        m_micButton->setText(QString());
        m_transcript->clear();
    } else if (state == State::Downloading) {
        m_status->setText(QStringLiteral("در حال دانلود مدل…"));
        m_downloadButton->setText(QStringLiteral("انصراف"));
        m_micButton->setText(QString());
    } else if (state == State::Idle) {
        m_status->setText(QStringLiteral("دکمه را بزنید و نام غذا را بگویید."));
        m_micButton->setText(QStringLiteral("شروع ضبط"));
        m_downloadButton->setText(QStringLiteral("انصراف"));
    } else if (state == State::Recording) {
        m_micButton->setText(QStringLiteral("توقف و تشخیص"));
    } else if (state == State::Transcribing) {
        m_status->setText(QStringLiteral("در حال تشخیص…"));
        m_micButton->setText(QStringLiteral("…"));
    } else if (state == State::Done) {
        m_status->setText(QStringLiteral("نتیجه تشخیص:"));
        m_micButton->setText(QStringLiteral("ضبط جدید"));
    }
}

void VoiceSearchDialog::startRecording()
{
    const QAudioDevice device = QMediaDevices::defaultAudioInput();
    if (device.isNull()) {
        m_status->setText(QStringLiteral("میکروفونی پیدا نشد - از تنظیمات سیستم بررسی کنید."));
        return;
    }

    QAudioFormat format;
    format.setSampleRate(16000);
    format.setChannelCount(1);
    format.setSampleFormat(QAudioFormat::Int16);
    if (!device.isFormatSupported(format))
        format = device.preferredFormat(); // the engine resamples anyway

    m_capture.clear();
    m_captureRate = format.sampleRate();
    m_source = new QAudioSource(device, format, this);
    m_captureDevice = m_source->start(); // push mode
    if (!m_captureDevice) {
        m_status->setText(QStringLiteral("شروع ضبط ممکن نشد - میکروفون در دسترس نیست."));
        m_source->deleteLater();
        m_source = nullptr;
        return;
    }
    connect(m_captureDevice, &QIODevice::readyRead, this, [this]() {
        if (m_captureDevice)
            m_capture.append(m_captureDevice->readAll());
    });

    m_recordClock.start();
    m_elapsedTimer->start();
    m_transcript->clear();
    m_text.clear();
    applyState(State::Recording);
}

void VoiceSearchDialog::stopRecordingAndTranscribe()
{
    m_elapsedTimer->stop();
    if (!m_source)
        return;
    if (m_captureDevice) {
        m_capture.append(m_captureDevice->readAll());
        m_captureDevice = nullptr;
    }
    m_source->stop();
    m_source->deleteLater();
    m_source = nullptr;

    if (m_capture.size() < 800) { // ~25 ms of mono 16-bit
        m_status->setText(QStringLiteral("صدایی ضبط نشد - دوباره تلاش کنید."));
        applyState(State::Idle);
        return;
    }
    applyState(State::Transcribing);
    VoiceSearchEngine::instance().transcribe(m_capture, m_captureRate);
}

void VoiceSearchDialog::resetTranscript()
{
    m_text.clear();
    m_transcript->clear();
    applyState(State::Idle);
}

//! Closing mid-recording must never fire a stray transcription job:
//! stop the hardware and drop the buffer instead.
void VoiceSearchDialog::abortCapture()
{
    m_elapsedTimer->stop();
    m_captureDevice = nullptr;
    if (m_source) {
        m_source->stop();
        m_source->deleteLater();
        m_source = nullptr;
    }
    m_capture.clear();
}

void VoiceSearchDialog::pickModelFile()
{
    const QString path = QFileDialog::getOpenFileName(
        this, QStringLiteral("انتخاب مدل whisper"), VoiceSearchEngine::defaultModelPath(),
        QStringLiteral("مدل whisper (*.bin);;همه فایل‌ها (*)"));
    if (path.isEmpty())
        return;
    VoiceSearchEngine::instance().setModelPath(path);
    applyState(State::Idle);
}

QString VoiceSearchDialog::transcribedText() const
{
    return m_text;
}

void VoiceSearchDialog::closeEvent(QCloseEvent *event)
{
    abortCapture();
    if (VoiceSearchEngine::instance().downloading())
        VoiceSearchEngine::instance().cancelDownload();
    QDialog::closeEvent(event);
}

#endif // IUT_HAVE_VOICE_SEARCH
