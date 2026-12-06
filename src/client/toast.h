#ifndef TOAST_H
#define TOAST_H

#include <QLabel>

class QPropertyAnimation;
class QTimer;

/*!
 * Non-blocking "snackbar" notification floating at the bottom of a
 * window - the feedback pattern every delivery app uses for "added to
 * cart" or "order placed" instead of a modal message box or a status
 * bar line the user never looks at.
 *
 *     Toast::show(this, QStringLiteral("به سبد اضافه شد"), Toast::Kind::Success);
 *
 * A window shows at most one toast; a new one replaces the old.
 */
class Toast : public QLabel
{
    Q_OBJECT
public:
    enum class Kind
    {
        Info,
        Success,
        Warning,
        Error
    };

    static Toast *show(QWidget *anchor, const QString &text, Kind kind = Kind::Info,
                       int durationMs = 2800);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;

private:
    Toast(QWidget *window, const QString &text, Kind kind, int durationMs);
    void reposition();
    void fadeOut();

    QTimer *m_timer = nullptr;
    QPropertyAnimation *m_fade = nullptr;
};

#endif // TOAST_H
