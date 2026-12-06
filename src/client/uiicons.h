#ifndef UIICONS_H
#define UIICONS_H

#include <QColor>
#include <QIcon>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QStyle>
#include <QWidget>
#include <QtMath>

/*!
 * Tiny vector icons painted at runtime.
 *
 * The bundled Vazirmatn typeface has no ♥ ★ ☾ ✓ glyphs and no emoji, so
 * those characters depended on whatever fallback font a machine happens
 * to have (and rendered as blanks on minimal installs).  Painting the few
 * icons the UI needs keeps them crisp, theme-coloured and identical on
 * Windows, Linux, macOS and Android - with no extra image assets.
 */
namespace UiIcons {

inline QPixmap canvas(int size, qreal dpr = 2.0)
{
    QPixmap pixmap(int(size * dpr), int(size * dpr));
    pixmap.setDevicePixelRatio(dpr);
    pixmap.fill(Qt::transparent);
    return pixmap;
}

inline QPainterPath heartPath(const QRectF &r)
{
    QPainterPath path;
    const qreal w = r.width();
    const qreal h = r.height();
    path.moveTo(r.left() + w * 0.5, r.top() + h * 0.92);
    path.cubicTo(r.left() + w * 0.12, r.top() + h * 0.64, r.left() - w * 0.02, r.top() + h * 0.36,
                 r.left() + w * 0.16, r.top() + h * 0.16);
    path.cubicTo(r.left() + w * 0.3, r.top() - h * 0.01, r.left() + w * 0.47, r.top() + h * 0.06,
                 r.left() + w * 0.5, r.top() + h * 0.24);
    path.cubicTo(r.left() + w * 0.53, r.top() + h * 0.06, r.left() + w * 0.7, r.top() - h * 0.01,
                 r.left() + w * 0.84, r.top() + h * 0.16);
    path.cubicTo(r.left() + w * 1.02, r.top() + h * 0.36, r.left() + w * 0.88, r.top() + h * 0.64,
                 r.left() + w * 0.5, r.top() + h * 0.92);
    path.closeSubpath();
    return path;
}

//! Filled (favourite) or outlined heart.
inline QIcon heart(bool filled, const QColor &color, int size = 20)
{
    QPixmap pixmap = canvas(size);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    const QRectF box(size * 0.1, size * 0.14, size * 0.8, size * 0.76);
    const QPainterPath path = heartPath(box);
    if (filled) {
        painter.fillPath(path, color);
    } else {
        painter.setPen(QPen(color, size * 0.09));
        painter.drawPath(path);
    }
    painter.end();
    return QIcon(pixmap);
}

inline QPainterPath starPath(const QRectF &r)
{
    QPainterPath path;
    const QPointF c = r.center();
    const qreal outer = qMin(r.width(), r.height()) / 2.0;
    const qreal inner = outer * 0.45;
    for (int i = 0; i < 10; ++i) {
        const qreal radius = (i % 2 == 0) ? outer : inner;
        const qreal angle = qDegreesToRadians(-90.0 + i * 36.0);
        const QPointF p(c.x() + radius * qCos(angle), c.y() + radius * qSin(angle));
        if (i == 0)
            path.moveTo(p);
        else
            path.lineTo(p);
    }
    path.closeSubpath();
    return path;
}

inline QPixmap star(const QColor &color, int size = 14)
{
    QPixmap pixmap = canvas(size);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.fillPath(starPath(QRectF(0, 0, size, size)), color);
    painter.end();
    return pixmap;
}

//! Crescent moon (switch to dark) or sun (switch to light).
inline QIcon themeToggle(bool currentlyDark, const QColor &color, int size = 20)
{
    QPixmap pixmap = canvas(size);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    if (currentlyDark) { // offer the sun
        painter.setBrush(color);
        const QPointF c(size / 2.0, size / 2.0);
        painter.drawEllipse(c, size * 0.2, size * 0.2);
        painter.setPen(QPen(color, size * 0.09, Qt::SolidLine, Qt::RoundCap));
        for (int i = 0; i < 8; ++i) {
            const qreal angle = qDegreesToRadians(i * 45.0);
            painter.drawLine(
                QPointF(c.x() + size * 0.31 * qCos(angle), c.y() + size * 0.31 * qSin(angle)),
                QPointF(c.x() + size * 0.43 * qCos(angle), c.y() + size * 0.43 * qSin(angle)));
        }
    } else { // offer the moon
        QPainterPath moon;
        moon.addEllipse(QRectF(size * 0.12, size * 0.12, size * 0.76, size * 0.76));
        QPainterPath bite;
        bite.addEllipse(QRectF(size * 0.36, size * 0.02, size * 0.66, size * 0.66));
        painter.fillPath(moon.subtracted(bite), color);
    }
    painter.end();
    return QIcon(pixmap);
}

//! Check mark used in feature lists and success messages.
inline QPixmap check(const QColor &color, int size = 16)
{
    QPixmap pixmap = canvas(size);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(color, size * 0.14, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    QPainterPath path;
    path.moveTo(size * 0.18, size * 0.52);
    path.lineTo(size * 0.42, size * 0.76);
    path.lineTo(size * 0.84, size * 0.26);
    painter.drawPath(path);
    painter.end();
    return pixmap;
}

//! Sets a stylesheet class and re-polishes, so the rule applies even to a
//! widget the style has already polished (e.g. QDialogButtonBox buttons).
inline void setStyleClass(QWidget *widget, const QString &styleClass)
{
    widget->setProperty("uiClass", styleClass);
    widget->style()->unpolish(widget);
    widget->style()->polish(widget);
}

} // namespace UiIcons

#endif // UIICONS_H
