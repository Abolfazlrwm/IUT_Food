#ifndef RESTAURANTCARD_H
#define RESTAURANTCARD_H

#include "datatypes.h"

#include <QFrame>

class QLabel;
class QToolButton;

/*!
 * One restaurant tile on the customer home grid - the "store card" of
 * SnappFood / Uber Eats / DoorDash: a coloured cover with the kitchen's
 * monogram, its name, cuisine and campus zone, the average rating and a
 * favourite heart.  Clicking anywhere on the card opens the menu.
 *
 * The demo data ships without photos, so the cover is painted from a
 * stable per-restaurant accent colour (UiFormat::accentFor).
 */
class RestaurantCard : public QFrame
{
    Q_OBJECT
public:
    explicit RestaurantCard(const RestaurantData &restaurant, QWidget *parent = nullptr);

    void setRating(double average, int count);
    void setFavorite(bool favorite);
    //! Hides the heart for anonymous sessions.
    void setFavoriteEnabled(bool enabled);

    const RestaurantData &restaurant() const { return m_restaurant; }

    static constexpr int kCardWidth = 236;
    static constexpr int kCardHeight = 214;

signals:
    void activated(int restaurantId, const QString &name);
    void favoriteToggled(int restaurantId, bool favorite);

protected:
    void paintEvent(QPaintEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    RestaurantData m_restaurant;
    bool m_favorite = false;
    QLabel *m_starLabel = nullptr;
    QLabel *m_ratingLabel = nullptr;
    QToolButton *m_favoriteButton = nullptr;
};

#endif // RESTAURANTCARD_H
