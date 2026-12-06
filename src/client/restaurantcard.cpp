#include "restaurantcard.h"

#include "thememanager.h"
#include "uiformat.h"
#include "uiicons.h"

#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QStyle>
#include <QToolButton>
#include <QVBoxLayout>

namespace {
constexpr int kCoverHeight = 98;
constexpr qreal kRadius = 16.0;
} // namespace

RestaurantCard::RestaurantCard(const RestaurantData &restaurant, QWidget *parent)
    : QFrame(parent), m_restaurant(restaurant)
{
    setObjectName(QStringLiteral("restaurantCard"));
    setAttribute(Qt::WA_Hover);
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::StrongFocus);
    setFixedSize(kCardWidth, kCardHeight);
    setLayoutDirection(Qt::RightToLeft);
    setToolTip(QStringLiteral("مشاهده منوی %1").arg(restaurant.name));
    setAccessibleName(restaurant.name);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(16, 10, 16, 14);
    layout->setSpacing(4);

    // Top row painted over the cover: the favourite heart.
    auto *topRow = new QHBoxLayout;
    topRow->setContentsMargins(0, 0, 0, 0);
    topRow->addStretch(1);
    m_favoriteButton = new QToolButton(this);
    m_favoriteButton->setObjectName(QStringLiteral("favoriteHeart"));
    m_favoriteButton->setCursor(Qt::PointingHandCursor);
    m_favoriteButton->setFixedSize(34, 34);
    connect(m_favoriteButton, &QToolButton::clicked, this, [this]() {
        setFavorite(!m_favorite);
        emit favoriteToggled(m_restaurant.id, m_favorite);
    });
    topRow->addWidget(m_favoriteButton);
    layout->addLayout(topRow);
    layout->addSpacing(kCoverHeight - 10 - 34 + 8);

    auto *name = new QLabel(restaurant.name, this);
    name->setObjectName(QStringLiteral("cardTitle"));
    name->setAttribute(Qt::WA_TransparentForMouseEvents);
    layout->addWidget(name);

    QStringList metaParts;
    if (!restaurant.type.isEmpty())
        metaParts << restaurant.type;
    if (!restaurant.location.isEmpty())
        metaParts << UiFormat::persianDigits(restaurant.location);
    auto *meta = new QLabel(metaParts.join(QStringLiteral("  •  ")), this);
    meta->setObjectName(QStringLiteral("mutedLabel"));
    meta->setAttribute(Qt::WA_TransparentForMouseEvents);
    layout->addWidget(meta);

    layout->addStretch(1);

    auto *bottomRow = new QHBoxLayout;
    bottomRow->setContentsMargins(0, 0, 0, 0);
    bottomRow->setSpacing(8);
    m_starLabel = new QLabel(this);
    m_starLabel->setPixmap(UiIcons::star(ThemeManager::color("star"), 14));
    m_starLabel->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_ratingLabel = new QLabel(this);
    m_ratingLabel->setObjectName(QStringLiteral("ratingPill"));
    m_ratingLabel->setAttribute(Qt::WA_TransparentForMouseEvents);
    bottomRow->addWidget(m_starLabel);
    bottomRow->addWidget(m_ratingLabel);
    bottomRow->addStretch(1);
    const QString priceText = UiFormat::priceRangeLabel(restaurant.priceRange);
    if (!priceText.isEmpty()) {
        auto *priceLabel = new QLabel(priceText, this);
        priceLabel->setObjectName(QStringLiteral("pricePill"));
        priceLabel->setAttribute(Qt::WA_TransparentForMouseEvents);
        bottomRow->addWidget(priceLabel);
    }
    layout->addLayout(bottomRow);

    setRating(0.0, 0);
    setFavorite(false);
}

void RestaurantCard::setRating(double average, int count)
{
    m_starLabel->setVisible(count > 0);
    if (count <= 0) {
        m_ratingLabel->setText(QStringLiteral("جدید"));
        m_ratingLabel->setToolTip(QStringLiteral("هنوز امتیازی ثبت نشده است"));
        return;
    }
    m_ratingLabel->setText(
        QStringLiteral("%1  (%2)").arg(UiFormat::rating(average), UiFormat::persianNumber(count)));
    m_ratingLabel->setToolTip(
        QStringLiteral("میانگین امتیاز از %1 نظر").arg(UiFormat::persianNumber(count)));
}

void RestaurantCard::setFavorite(bool favorite)
{
    m_favorite = favorite;
    m_favoriteButton->setIcon(
        UiIcons::heart(favorite, favorite ? QColor(0xd6, 0x45, 0x3d) : QColor(0x6b, 0x70, 0x68)));
    m_favoriteButton->setIconSize(QSize(18, 18));
    m_favoriteButton->setProperty("active", favorite);
    m_favoriteButton->setToolTip(
        favorite ? QStringLiteral("حذف از علاقه‌مندی‌ها")
                 : QStringLiteral("افزودن به علاقه‌مندی‌ها"));
    // re-polish so the [active="true"] selector picks the new state up
    m_favoriteButton->style()->unpolish(m_favoriteButton);
    m_favoriteButton->style()->polish(m_favoriteButton);
}

void RestaurantCard::setFavoriteEnabled(bool enabled)
{
    m_favoriteButton->setVisible(enabled);
}

void RestaurantCard::paintEvent(QPaintEvent *event)
{
    QFrame::paintEvent(event); // stylesheet background + border

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);

    // Cover: rounded top corners, square bottom edge.
    const QRectF cover(1, 1, width() - 2, kCoverHeight);
    QPainterPath path;
    path.moveTo(cover.left(), cover.bottom());
    path.lineTo(cover.left(), cover.top() + kRadius);
    path.quadTo(cover.topLeft(), QPointF(cover.left() + kRadius, cover.top()));
    path.lineTo(cover.right() - kRadius, cover.top());
    path.quadTo(cover.topRight(), QPointF(cover.right(), cover.top() + kRadius));
    path.lineTo(cover.right(), cover.bottom());
    path.closeSubpath();

    const QColor accent = UiFormat::accentFor(m_restaurant.name);
    QLinearGradient gradient(cover.topLeft(), cover.bottomRight());
    gradient.setColorAt(0.0, accent.lighter(118));
    gradient.setColorAt(1.0, accent.darker(112));
    painter.fillPath(path, gradient);

    // Decorative soft circles, like the illustrated covers of food apps.
    painter.setClipPath(path);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(255, 255, 255, 34));
    painter.drawEllipse(QPointF(cover.left() + 30, cover.bottom() - 8), 54, 54);
    painter.setBrush(QColor(255, 255, 255, 22));
    painter.drawEllipse(QPointF(cover.center().x() - 10, cover.top() - 6), 40, 40);
    painter.setClipping(false);

    // Monogram avatar overlapping the cover's bottom edge (RTL: right side).
    const qreal avatarSize = 52;
    const QRectF avatar(width() - 16 - avatarSize, cover.bottom() - avatarSize * 0.62, avatarSize,
                        avatarSize);
    painter.setBrush(ThemeManager::isDark() ? QColor(0x20, 0x29, 0x23) : QColor(Qt::white));
    painter.drawEllipse(avatar.adjusted(-3, -3, 3, 3));
    painter.setBrush(accent);
    painter.drawEllipse(avatar);
    QFont monoFont = font();
    monoFont.setPixelSize(24);
    monoFont.setBold(true);
    painter.setFont(monoFont);
    painter.setPen(Qt::white);
    painter.drawText(avatar, Qt::AlignCenter, UiFormat::monogram(m_restaurant.name));

    // Keyboard focus ring.
    if (hasFocus()) {
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(accent, 2));
        painter.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), kRadius, kRadius);
    }
}

void RestaurantCard::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && rect().contains(event->position().toPoint()))
        emit activated(m_restaurant.id, m_restaurant.name);
    QFrame::mouseReleaseEvent(event);
}

void RestaurantCard::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter ||
        event->key() == Qt::Key_Space) {
        emit activated(m_restaurant.id, m_restaurant.name);
        return;
    }
    QFrame::keyPressEvent(event);
}
