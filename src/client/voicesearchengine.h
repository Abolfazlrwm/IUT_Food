#ifndef VOICESEARCHENGINE_H
#define VOICESEARCHENGINE_H

#ifdef IUT_HAVE_VOICE_SEARCH

#include <QByteArray>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QUrl>

#include <memory>
#include <mutex>

struct whisper_context;
class QNetworkAccessManager;
class QNetworkReply;

/*!
 * v2.16: the offline speech-to-text core behind the kitchen voice
 * search.  A short microphone recording (or any WAV file) is
 * transcribed locally with whisper.cpp - nothing ever leaves the
 * machine - and the transcript lands in the dish search field the
 * user was already typing into.
 *
 * The ggml model is NOT bundled.  On first use the engine downloads
 * the pinned multilingual "tiny" model (~75 MiB, Hugging Face) into
 * the per-user application data directory; a user-supplied .bin file
 * (setModelPath) works offline from day one.  The model file is the
 * only voice-search download and it is cached for every later run.
 *
 * Recognition quality for Persian improves with model size: the
 * managed default keeps the first run cheap and fast, and any larger
 * whisper.cpp ggml model can be dropped in without a rebuild.
 *
 * The decoder is biased toward the menu: dish and kitchen names travel
 * as whisper's initial_prompt, so "پیتزا" or a dish on the local menu
 * recognizes far more reliably than open-domain speech would.
 *
 * The whole class only exists when CMake turned the feature on
 * (IUT_ENABLE_VOICE_SEARCH: desktop builds with Qt Multimedia - the
 * Android cross-build and the server-only container compile it out).
 */
class VoiceSearchEngine : public QObject
{
    Q_OBJECT
public:
    static VoiceSearchEngine &instance();

    //! True when a loadable ggml model is on disk (managed download or
    //! a user-picked file).  The UI uses this to decide between the
    //! download panel and the mic.
    bool modelInstalled() const;

    //! The model file the next transcription will load; empty when
    //! modelInstalled() is false.
    QString modelPath() const;

    //! Persists a user-chosen ggml model file for every later launch
    //! (Settings key voice/modelPath).  An empty \p path falls back to
    //! the managed download location.
    void setModelPath(const QString &path);

    //! Managed model location: <AppDataLocation>/models/ggml-tiny.bin.
    static QString defaultModelPath();

    //! Where the managed model comes from (pinned whisper.cpp release
    //! asset on Hugging Face, fetched over the user's own connection).
    static QUrl defaultModelUrl();

    //! Human-readable size of the managed model, for the download hint.
    static QString defaultModelSizeHint();

    //! Dish and kitchen names fed to the decoder as a vocabulary bias.
    void setVocabulary(const QStringList &names);

    //! Starts (or restarts) the managed model download.  Exactly one
    //! of modelReady()/modelFailed() fires when it ends.
    void downloadModel();

    //! Drops an in-flight download; no signals fire afterwards.
    void cancelDownload();

    bool downloading() const;

    //! Decodes a 16-bit mono WAV file into raw PCM samples (any input
    //! sample rate is linearly resampled to whisper's 16 kHz).
    //! Returns an empty array and sets \p error on a malformed file.
    static QByteArray readWavPcm16Mono(const QString &path, int *sampleRate = nullptr,
                                       QString *error = nullptr);

    //! Turns a raw transcript into a dish-search needle: surrounding
    //! punctuation and quotes go, the ZWNJ/RLM control marks go,
    //! whitespace collapses.  Static so tests and callers share the
    //! exact rule the search field sees.
    static QString normalizeQuery(const QString &transcript);

    //! Snaps a transcript toward the menu vocabulary.  A transcript the
    //! menu already contains passes through untouched; a near miss (the
    //! small models are one letter off "پیتزا" every few tries) becomes
    //! the closest dish or kitchen word, and anything too far away stays
    //! as-is - the search field shows exactly what was heard.  Static
    //! and pure so the tests pin the rule without a model.
    static QString snapToVocabulary(const QString &transcript, const QStringList &vocabulary);

public slots:
    //! Transcribes 16-bit mono little-endian PCM captured at \p
    //! sampleRate (16 kHz straight from QAudioSource).  The work runs
    //! on the global thread pool - the GUI thread only ever sees the
    //! finished transcribed()/failed() signal, delivered through the
    //! queued connection so the dialog can update safely.
    void transcribe(const QByteArray &pcm, int sampleRate = 16000);

    //! Convenience path for the settings preview and the tests: decode
    //! a WAV file, then transcribe it.
    void transcribeFile(const QString &wavPath);

signals:
    void downloadProgress(qint64 received, qint64 total);
    void modelReady();
    void modelFailed(const QString &message);

    void transcribed(const QString &text);
    void failed(const QString &message);

private:
    VoiceSearchEngine();
    ~VoiceSearchEngine() override;
    VoiceSearchEngine(const VoiceSearchEngine &) = delete;
    VoiceSearchEngine &operator=(const VoiceSearchEngine &) = delete;

    struct WhisperContextDeleter
    {
        void operator()(whisper_context *ctx) const noexcept;
    };

    //! Loads (or reuses) the whisper context for the model on disk;
    //! caller must hold m_mutex.  Returns nullptr with *error set on
    //! failure.  The borrowed pointer is valid until the next load.
    whisper_context *ensureContextLocked(QString *error);

    QString resolveModelPath() const;

    mutable std::mutex m_mutex; // guards the context below
    std::unique_ptr<whisper_context, WhisperContextDeleter> m_ctx;
    QString m_loadedModelPath; // what m_ctx was built from

    QStringList m_vocabulary; // decoder bias + transcript snapping

    QNetworkAccessManager *m_network = nullptr;
    QNetworkReply *m_reply = nullptr; // guarded by m_mutex too
};

#endif // IUT_HAVE_VOICE_SEARCH
#endif // VOICESEARCHENGINE_H
