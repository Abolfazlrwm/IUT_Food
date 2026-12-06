#include "restaurantdelegate.h"

#include "datatypes.h"
#include "thememanager.h"
#include "uiformat.h"

#include <QPainter>
#include <QPainterPath>

RestaurantDelegate::RestaurantDelegate(QObject *parent) : QStyledItemDelegate(parent)
{
}

// v2.18: painted directly with the theme tokens.  The old delegate
// instantiated a whole QWidget per row on every repaint and hard-coded a
// light-blue selection colour that clashed with both themes.
void RestaurantDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option,
                               const QModelIndex &index) const
{
    if (!index.data().canConvert<RestaurantData>())
        return;
    const RestaurantData restaurant = qvariant_cast<RestaurantData>(index.data());

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);

    const QRectF card = QRectF(option.rect).adjusted(4, 4, -4, -4);
    const bool selected = option.state & QStyle::State_Selected;
    const bool hovered = option.state & QStyle::State_MouseOver;
    painter->setPen(QPen(selected || hovered ? ThemeManager::color("primarySoftBorder")
                                             : ThemeManager::color("border"),
                         1));
    painter->setBrush(
        selected ? ThemeManager::color("primarySoft")
                 : (hovered ? ThemeManager::color("surface2") : ThemeManager::color("surface")));
    painter->drawRoundedRect(card, 12, 12);

    // Monogram avatar on the right (RTL).
    const qreal avatarSize = 44;
    const QRectF avatar(card.right() - 14 - avatarSize, card.center().y() - avatarSize / 2,
                        avatarSize, avatarSize);
    painter->setPen(Qt::NoPen);
    painter->setBrush(UiFormat::accentFor(restaurant.name));
    painter->drawEllipse(avatar);
    QFont font = option.font;
    font.setPixelSize(19);
    font.setBold(true);
    painter->setFont(font);
    painter->setPen(Qt::white);
    painter->drawText(avatar, Qt::AlignCenter, UiFormat::monogram(restaurant.name));

    // Name + meta line.
    const QRectF textRect(card.left() + 40, card.top() + 10, avatar.left() - card.left() - 52,
                          card.height() - 20);
    font.setPixelSize(15);
    painter->setFont(font);
    painter->setPen(ThemeManager::color("text"));
    painter->drawText(textRect, Qt::AlignRight | Qt::AlignTop, restaurant.name);

    QStringList meta;
    if (!restaurant.type.isEmpty())
        meta << restaurant.type;
    if (!restaurant.location.isEmpty())
        meta << UiFormat::persianDigits(restaurant.location);
    const QString price = UiFormat::priceRangeLabel(restaurant.priceRange);
    if (!price.isEmpty())
        meta << price;
    font.setBold(false);
    font.setPixelSize(12);
    painter->setFont(font);
    painter->setPen(ThemeManager::color("textMuted"));
    painter->drawText(textRect, Qt::AlignRight | Qt::AlignBottom,
                      meta.join(QStringLiteral("  •  ")));

    // "open menu" chevron on the far left (painted: no glyph dependency).
    painter->setPen(QPen(ThemeManager::color(hovered || selected ? "primary" : "textMuted"), 2,
                         Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    const QPointF tip(card.left() + 18, card.center().y());
    painter->drawPolyline(QPolygonF{tip + QPointF(6, -6), tip, tip + QPointF(6, 6)});

    painter->restore();
}

QSize RestaurantDelegate::sizeHint(const QStyleOptionViewItem &option,
                                   const QModelIndex &index) const
{
    Q_UNUSED(option);
    Q_UNUSED(index);
    return QSize(260, 76);
}
