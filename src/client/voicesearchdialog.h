#ifndef VOICESEARCHDIALOG_H
#define VOICESEARCHDIALOG_H

#ifdef IUT_HAVE_VOICE_SEARCH

#include <QByteArray>
#include <QDialog>
#include <QElapsedTimer>

class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QAudioSource;
class QTimer;

/*!
 * v2.16: the kitchen voice-search capture window.  One button does the
 * whole job - press once to record, press again to stop and transcribe;
 * the transcript lands in a preview and the "ثبت" button drops it into
 * the search field the user came from.
 *
 * The model panel is part of the dialog on purpose: the first voice
 * search on a fresh machine needs the one-time ggml download, and the
 * progress belongs exactly where the question "why is this not
 * listening?" is being asked.  An offline user can skip the download
 * entirely and point the engine at a local .bin file.
 */
class VoiceSearchDialog : public QDialog
{
    Q_OBJECT
public:
    explicit VoiceSearchDialog(QWidget *parent = nullptr);
    ~VoiceSearchDialog() override;

    //! The accepted transcript (normalized query), empty when rejected.
    QString transcribedText() const;

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    enum class State
    {
        NoModel,
        Downloading,
        Idle,
        Recording,
        Transcribing,
        Done
    };

    void applyState(State state);
    void startRecording();
    void stopRecordingAndTranscribe();
    void resetTranscript();
    void pickModelFile();
    //! Stops the audio hardware and drops the buffer without firing a
    //! transcription job - the close-event path.
    void abortCapture();

    QLabel *m_title = nullptr;
    QLabel *m_status = nullptr;
    QLabel *m_transcript = nullptr;
    QLabel *m_modelHint = nullptr;
    QProgressBar *m_downloadBar = nullptr;
    QPushButton *m_downloadButton = nullptr;
    QPushButton *m_pickModelButton = nullptr;
    QPushButton *m_micButton = nullptr;
    QPushButton *m_acceptButton = nullptr;
    QPushButton *m_retryButton = nullptr;
    QTimer *m_elapsedTimer = nullptr;
    QElapsedTimer m_recordClock;

    State m_state = State::NoModel;
    QString m_text;
    QByteArray m_capture;
    int m_captureRate = 16000;
    QAudioSource *m_source = nullptr;
    QIODevice *m_captureDevice = nullptr;
};

#endif // IUT_HAVE_VOICE_SEARCH
#endif // VOICESEARCHDIALOG_H
