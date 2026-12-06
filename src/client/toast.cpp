#include "toast.h"

#include <QEvent>
#include <QGraphicsOpacityEffect>
#include <QPointer>
#include <QPropertyAnimation>
#include <QTimer>

namespace {
const char *kToastProperty = "_iut_active_toast";
} // namespace

Toast *Toast::show(QWidget *anchor, const QString &text, Kind kind, int durationMs)
{
    if (!anchor)
        return nullptr;
    QWidget *window = anchor->window();

    // One toast per window: replace the previous one immediately.
    const QVariant previous = window->property(kToastProperty);
    if (previous.isValid()) {
        if (auto *old = qobject_cast<Toast *>(previous.value<QObject *>()))
            old->deleteLater();
    }

    auto *toast = new Toast(window, text, kind, durationMs);
    window->setProperty(kToastProperty, QVariant::fromValue<QObject *>(toast));
    return toast;
}

Toast::Toast(QWidget *window, const QString &text, Kind kind, int durationMs) : QLabel(window)
{
    setObjectName(QStringLiteral("toast"));
    const char *kindName = "info";
    switch (kind) {
    case Kind::Success:
        kindName = "success";
        break;
    case Kind::Warning:
        kindName = "warning";
        break;
    case Kind::Error:
        kindName = "error";
        break;
    case Kind::Info:
        break;
    }
    setProperty("kind", QString::fromLatin1(kindName));
    setText(text);
    setWordWrap(true);
    setAlignment(Qt::AlignCenter);
    setLayoutDirection(Qt::RightToLeft);
    setCursor(Qt::PointingHandCursor);
    setAttribute(Qt::WA_DeleteOnClose);
    setMaximumWidth(qMin(520, window->width() - 48));

    auto *opacity = new QGraphicsOpacityEffect(this);
    opacity->setOpacity(0.0);
    setGraphicsEffect(opacity);
    m_fade = new QPropertyAnimation(opacity, "opacity", this);

    window->installEventFilter(this);
    adjustSize();
    reposition();
    QLabel::show();
    raise();

    m_fade->setDuration(180);
    m_fade->setStartValue(0.0);
    m_fade->setEndValue(1.0);
    m_fade->start();

    m_timer = new QTimer(this);
    m_timer->setSingleShot(true);
    connect(m_timer, &QTimer::timeout, this, &Toast::fadeOut);
    m_timer->start(durationMs);
}

void Toast::reposition()
{
    QWidget *window = parentWidget();
    if (!window)
        return;
    setMaximumWidth(qMax(200, qMin(520, window->width() - 48)));
    adjustSize();
    const int x = (window->width() - width()) / 2;
    const int y = window->height() - height() - 42;
    move(x, qMax(0, y));
}

void Toast::fadeOut()
{
    m_fade->stop();
    m_fade->setDuration(260);
    m_fade->setStartValue(m_fade->currentValue().isValid() ? m_fade->currentValue() : 1.0);
    m_fade->setEndValue(0.0);
    connect(m_fade, &QPropertyAnimation::finished, this, &QWidget::close, Qt::UniqueConnection);
    m_fade->start();
}

bool Toast::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == parentWidget() && event->type() == QEvent::Resize)
        reposition();
    return QLabel::eventFilter(watched, event);
}

void Toast::mousePressEvent(QMouseEvent *event)
{
    Q_UNUSED(event);
    fadeOut();
}
