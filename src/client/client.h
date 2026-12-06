#ifndef CLIENT_H
#define CLIENT_H

#include "datatypes.h"

#include <QJsonObject>
#include <QList>
#include <QMainWindow>

class DataBaseHandler;
class ProfilePanel;
class ShoppingCartPopup;
class OrderTrackerDialog;
class RestaurantCard;
class QButtonGroup;
class QCheckBox;
class QComboBox;
class QGridLayout;
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QMenu;
class QAction;
class QToolButton;
class QWidget;

namespace Ui {
class Client;
}

//! Signed-in customer workspace: browse restaurants, order food and
//! follow each order's status and chat.
//!
//! v2.18 home screen, modelled on the marketplace apps (SnappFood, Uber
//! Eats, DoorDash): an app bar with search, orders and a cart button that
//! carries a live item count; an offer banner; cuisine chips; and a grid
//! of restaurant cards that filters instantly while typing.  Pressing
//! Enter still opens the full results window, which also searches dishes.
class Client : public QMainWindow
{
    Q_OBJECT
public:
    explicit Client(int userId, const QString &username, DataBaseHandler *dbHandler,
                    QWidget *parent = nullptr);
    ~Client() override;

    int userId() const { return m_userId; }
    QString username() const { return m_username; }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private slots:
    // Explicitly connected (no on_<name>_<signal> auto-connection magic).
    void showSearchResults();
    void openProfile();
    void onCartMenuAboutToShow();
    void onShowCheckoutDialog();

    void onNetworkStatusChanged();
    void onServerJsonReceived(const QJsonObject &response);
    void onServerVersionReceived(const QString &version);
    void onOutdatedClient(const QString &serverVersion);
    void onOrderStatusUpdated(const QJsonObject &orderData);
    void onNewChatMessage(const QJsonObject &chatData);

signals:
    void historyChanged();

private:
    void buildHome();
    QWidget *buildAppBar();
    QWidget *buildOfferBanner();
    void createCartMenu();
    void setupShortcuts();

    //! Single entry point for every "add to cart" in the workspace: one
    //! order = one kitchen, so a dish from another restaurant asks first.
    void addToCart(const QJsonObject &foodData, int quantity);
    void refreshCartButton();

    void reloadRestaurants();    //!< local DB + server cache -> m_restaurants
    void rebuildCategoryChips(); //!< one chip per cuisine actually present
    void applyHomeFilters();     //!< chips + zone + favourites + typed text
    void relayoutGrid();         //!< reflow cards to the current width
    void requestRestaurantsFromServer();
    void openMenu(int restaurantId, const QString &name);

    Ui::Client *ui;
    DataBaseHandler *m_dbHandler;
    int m_userId;
    QString m_username;

    // app bar
    QLineEdit *m_searchEdit = nullptr;
    QToolButton *m_cartButton = nullptr;
    QToolButton *m_themeButton = nullptr;

    // home filters + grid
    QHBoxLayout *m_chipLayout = nullptr;
    QButtonGroup *m_chipGroup = nullptr;
    QString m_selectedType;
    QComboBox *m_locationCombo = nullptr;
    QCheckBox *m_favoritesOnly = nullptr;
    QLabel *m_resultCount = nullptr;
    QLabel *m_emptyState = nullptr;
    QWidget *m_gridHost = nullptr;
    QGridLayout *m_grid = nullptr;
    QList<RestaurantData> m_restaurants;
    QList<RestaurantCard *> m_cards;
    QList<RestaurantCard *> m_visibleCards;
    int m_gridColumns = 0;

    //! v2.8: permanent status-bar widgets - the link state and the
    //! server release stay visible instead of flashing for 4 seconds.
    QLabel *m_connLabel = nullptr;
    QLabel *m_serverLabel = nullptr;

    ProfilePanel *m_profilePanel = nullptr;
    ShoppingCartPopup *m_cartPopup = nullptr;
    QMenu *m_cartMenu = nullptr;
    OrderTrackerDialog *m_trackerDialog = nullptr;
    bool m_checkoutPending = false;
    QJsonObject m_pendingCheckoutPayload;
};

#endif // CLIENT_H
