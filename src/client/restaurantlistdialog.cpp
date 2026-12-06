#include "restaurantlistdialog.h"
#include "ui_restaurantlistdialog.h"

#include "databasehandler.h"
#include "menuitemwidget.h"
#include "menudialog.h"
#include "networkmanager.h"
#include "restaurantdelegate.h"
#include "restaurantmodel.h"
#include "thememanager.h"
#include "uiicons.h"

#ifdef IUT_HAVE_VOICE_SEARCH
#include "voicesearchdialog.h"
#include "voicesearchengine.h"
#endif

#include <QAction>
#include <QCheckBox>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSet>
#include <QVBoxLayout>

#include <utility>

RestaurantListDialog::RestaurantListDialog(const QString &name, const QString &type,
                                           const QString &location, DataBaseHandler *dbHandler,
                                           int userId, QWidget *parent)
    : QDialog(parent), ui(new Ui::RestaurantListDialog), m_dbHandler(dbHandler), m_nameFilter(name),
      m_typeFilter(type), m_locationFilter(location), m_userId(userId)
{
    ui->setupUi(this);
    setWindowTitle(
        m_nameFilter.trimmed().isEmpty()
            ? QStringLiteral("رستوران‌ها")
            : QStringLiteral("نتایج جست‌وجوی «%1»").arg(m_nameFilter.trimmed()));
    resize(660, 720);
    if (auto *closeButton = ui->buttonBox->button(QDialogButtonBox::Close)) {
        closeButton->setText(QStringLiteral("بستن"));
        UiIcons::setStyleClass(closeButton, QStringLiteral("ghost"));
    }
    connect(ui->buttonBox, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(ui->buttonBox, &QDialogButtonBox::accepted, this, &QDialog::accept);

    // Favorites-only filter above the list (only useful when signed in).
    if (m_userId > 0) {
        m_favOnlyCheck = new QCheckBox(QStringLiteral("فقط علاقه‌مندی‌ها"), this);
        m_favOnlyCheck->setCursor(Qt::PointingHandCursor);
        qobject_cast<QVBoxLayout *>(layout())->insertWidget(0, m_favOnlyCheck);
        connect(m_favOnlyCheck, &QCheckBox::toggled, this,
                &RestaurantListDialog::populateModelFromDb);
    }

    // v2.10: instant search over whatever this list is showing - pure
    // client-side, so narrowing the list while typing costs no
    // round-trip.  Works on top of the launcher's name/type/location
    // filters and the favorites toggle, not instead of them.
    m_searchEdit = new QLineEdit(this);
#ifdef IUT_HAVE_VOICE_SEARCH
    m_searchEdit->setPlaceholderText(QStringLiteral("جستجو در همین فهرست… یا نام غذا را بگویید"));
#else
    m_searchEdit->setPlaceholderText(QStringLiteral("جستجو در همین فهرست…"));
#endif
    m_searchEdit->setClearButtonEnabled(true);
    qobject_cast<QVBoxLayout *>(layout())->insertWidget(0, m_searchEdit);

#ifdef IUT_HAVE_VOICE_SEARCH
    // v2.16: the kitchen's voice entry point inside the results window.
    // The decoder is biased with this machine's dish/kitchen names, and
    // an accepted transcript re-enters the exact same search pipeline a
    // typed query would take - local filters, then the wire.
    QAction *micAction = m_searchEdit->addAction(QIcon(ThemeManager::isDark()
                                                           ? QStringLiteral(":/icons/mic-dark.png")
                                                           : QStringLiteral(":/icons/mic.png")),
                                                 QLineEdit::TrailingPosition);
    micAction->setToolTip(QStringLiteral(
        "جست‌وجوی صوتی آشپزخانه: نام غذا را بگویید"));
    micAction->setVisible(VoiceSearchEngine::instance().modelInstalled());
    VoiceSearchEngine::instance().setVocabulary(m_dbHandler->vocabularyNames());
    connect(micAction, &QAction::triggered, this, [this, micAction]() {
        VoiceSearchDialog dialog(this);
        dialog.exec();
        micAction->setVisible(VoiceSearchEngine::instance().modelInstalled());
        if (dialog.result() == QDialog::Accepted && !dialog.transcribedText().isEmpty())
            rerunSearchWith(dialog.transcribedText());
    });
#endif

    m_model = new RestaurantModel(this);
    ui->restaurantListView->setModel(m_model);
    ui->restaurantListView->setItemDelegate(new RestaurantDelegate(this));
    ui->restaurantListView->setSelectionMode(QAbstractItemView::SingleSelection);
    ui->restaurantListView->setMouseTracking(true); // hover highlight in the delegate
    ui->restaurantListView->setCursor(Qt::PointingHandCursor);
    ui->restaurantListView->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    connect(m_searchEdit, &QLineEdit::textChanged, m_model, &RestaurantModel::setNameFilter);

    connect(ui->restaurantListView, &QListView::clicked, this,
            &RestaurantListDialog::onRestaurantItemClicked);

    // v2.14: the dish section under the restaurant list.  The launcher's
    // query ("who serves X?") now searches every approved kitchen, not
    // just this machine's database; rows reuse the menu's add-to-cart
    // widget, each stamped with its kitchen's name.  Local matches
    // render first, then the server's authoritative answer replaces the
    // section once it arrives.
    auto *box = qobject_cast<QVBoxLayout *>(layout());
    const int listRow = box->indexOf(ui->restaurantListView);
    m_foodHeader = new QLabel(this);
    m_foodHeader->setObjectName(QStringLiteral("sectionTitle"));
    m_foodHeader->setVisible(false);
    box->insertWidget(listRow + 1, m_foodHeader);
    m_foodList = new QListWidget(this);
    m_foodList->setProperty("uiClass", QStringLiteral("cardList"));
    m_foodList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_foodList->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_foodList->setSelectionMode(QAbstractItemView::NoSelection);
    m_foodList->setFocusPolicy(Qt::NoFocus);
    m_foodList->setVisible(false);
    box->insertWidget(listRow + 2, m_foodList);
    connect(m_searchEdit, &QLineEdit::textChanged, this, &RestaurantListDialog::applyDishFilter);
    connect(&NetworkManager::instance(), &NetworkManager::jsonReceived, this,
            &RestaurantListDialog::onFoodsReceived);

    // Fill the view immediately from the local database...
    populateModelFromDb();
    populateFoodListFromDb();

    // ...then ask the server for the latest list and refresh once the
    // answer arrives.  (The old build sent the request twice, connected
    // the response slot twice and processed every answer twice.)
    connect(&NetworkManager::instance(), &NetworkManager::restaurantsReceived, this,
            &RestaurantListDialog::onRestaurantsReceived);
    if (NetworkManager::instance().isConnected()) {
        QJsonObject request;
        request[QLatin1String("command")] = QLatin1String("get_restaurants");
        request[QLatin1String("name")] = m_nameFilter;
        request[QLatin1String("type")] = m_typeFilter;
        request[QLatin1String("location")] = m_locationFilter;
        NetworkManager::instance().sendJson(request);

        // Same pattern for the dishes - only worth a round-trip when the
        // launcher actually typed something to look for.
        if (!m_nameFilter.trimmed().isEmpty()) {
            QJsonObject search;
            search[QLatin1String("command")] = QLatin1String("search_foods");
            search[QLatin1String("query")] = m_nameFilter;
            NetworkManager::instance().sendJson(search);
        }
    }
}

RestaurantListDialog::~RestaurantListDialog()
{
    delete ui;
}

void RestaurantListDialog::onRestaurantsReceived(const QJsonArray &restaurantsData)
{
    // Refresh the client-side cache with the server answer...
    m_dbHandler->clearRestaurantsTable();
    for (const QJsonValue &value : restaurantsData)
        m_dbHandler->addRestaurant(value.toObject());

    // ...and redraw the view (local rows + newly cached server rows).
    populateModelFromDb();
}

void RestaurantListDialog::populateModelFromDb()
{
    if (!m_dbHandler)
        return;

    // Favorites-only mode: restrict both sources to the bookmarked ids.
    QVector<int> onlyIds;
    if (m_favOnlyCheck && m_favOnlyCheck->isChecked())
        onlyIds = m_dbHandler->getFavoriteRestaurantIds(m_userId);

    QSqlQuery query =
        m_dbHandler->getAllRestaurants(m_typeFilter, m_locationFilter, m_nameFilter, onlyIds);
    m_model->populateData(query);

    // Server-served restaurants arrive through the cache table; rows that
    // also exist locally are already visible, so only append new ones.
    QSqlQuery cached =
        m_dbHandler->getCachedRestaurants(m_typeFilter, m_locationFilter, m_nameFilter, onlyIds);
    m_model->appendUnique(cached);
}

void RestaurantListDialog::populateFoodListFromDb()
{
    m_localFoods = QJsonArray();
    if (m_dbHandler && !m_nameFilter.trimmed().isEmpty()) {
        // The local database only knows the kitchens registered on this
        // machine; the server answer covers every approved one and lands
        // in onFoodsReceived().
        QSqlQuery query = m_dbHandler->searchFoods(m_nameFilter);
        while (query.next()) {
            QJsonObject foodData;
            foodData[QLatin1String("id")] = query.value(QStringLiteral("id")).toInt();
            foodData[QLatin1String("restaurant_id")] =
                query.value(QStringLiteral("restaurant_id")).toInt();
            foodData[QLatin1String("restaurant_name")] =
                query.value(QStringLiteral("restaurant_name")).toString();
            foodData[QLatin1String("name")] = query.value(QStringLiteral("name")).toString();
            foodData[QLatin1String("price")] = query.value(QStringLiteral("price")).toDouble();
            foodData[QLatin1String("description")] =
                query.value(QStringLiteral("description")).toString();
            m_localFoods.append(foodData);
        }
    }
    renderFoodList(m_localFoods);
}

void RestaurantListDialog::onFoodsReceived(const QJsonObject &message)
{
    if (message.value(QLatin1String("command")).toString() != QLatin1String("search_foods") ||
        message.value(QLatin1String("success")).toBool() != true)
        return;

    // Server rows are authoritative; local-only rows (kitchens that
    // exist only on this machine) survive the refresh, the same merge
    // rule the restaurant list applies to its cache.
    const QJsonArray serverFoods = message.value(QLatin1String("foods")).toArray();
    const auto keyOf = [](const QJsonObject &food) {
        return QStringLiteral("%1:%2")
            .arg(food.value(QLatin1String("restaurant_id")).toInt())
            .arg(food.value(QLatin1String("id")).toInt());
    };
    QSet<QString> seen;
    QJsonArray merged;
    for (const QJsonValue &value : serverFoods) {
        seen.insert(keyOf(value.toObject()));
        merged.append(value);
    }
    for (const QJsonValue &value : std::as_const(m_localFoods))
        if (!seen.contains(keyOf(value.toObject())))
            merged.append(value);
    renderFoodList(merged);
}

void RestaurantListDialog::renderFoodList(const QJsonArray &rows)
{
    m_foodList->clear();
    for (const QJsonValue &value : rows)
        appendFoodRow(value.toObject());

    // The section only earns its place when something was found; an
    // empty dish list stays invisible instead of punching a hole into
    // the dialog.
    const int count = rows.size();
    m_foodHeader->setVisible(count > 0);
    m_foodList->setVisible(count > 0);
    if (count > 0)
        m_foodHeader->setText(
            QStringLiteral(
                "غذاهای مرتبط با «%1» — %2 نتیجه در همه‌ی رستوران‌ها")
                .arg(m_nameFilter.trimmed())
                .arg(count));
    applyDishFilter();
}

void RestaurantListDialog::appendFoodRow(const QJsonObject &foodData)
{
    auto *item = new QListWidgetItem(m_foodList);
    auto *widget = new MenuItemWidget(foodData, m_foodList);
    connect(widget, &MenuItemWidget::addToCartRequested, this,
            &RestaurantListDialog::itemAddedToCart);
    item->setSizeHint(widget->sizeHint());
    item->setData(Qt::UserRole, foodData.value(QLatin1String("name")).toString());
    m_foodList->setItemWidget(item, widget);
}

void RestaurantListDialog::applyDishFilter()
{
    if (!m_foodList)
        return;
    // Same forgiving matching as the restaurant list and the menu
    // dialog: strip the ZWNJ and the RTL mark, ignore case, "contains".
    QString needle = m_searchEdit ? m_searchEdit->text().trimmed() : QString();
    needle.remove(QChar(0x200C)); // ZWNJ
    needle.remove(QChar(0x200F)); // RLM
    const bool showAll = needle.isEmpty();
    for (int row = 0; row < m_foodList->count(); ++row) {
        QString name = m_foodList->item(row)->data(Qt::UserRole).toString();
        name.remove(QChar(0x200C));
        name.remove(QChar(0x200F));
        m_foodList->item(row)->setHidden(!showAll && !name.contains(needle, Qt::CaseInsensitive));
    }
}

void RestaurantListDialog::onRestaurantItemClicked(const QModelIndex &index)
{
    const RestaurantData restaurant = m_model->getRestaurant(index.row());
    if (restaurant.id <= 0)
        return;

    MenuDialog menuDialog(restaurant.id, restaurant.name, m_dbHandler, m_userId, this);
    connect(&menuDialog, &MenuDialog::itemAddedToCart, this,
            &RestaurantListDialog::itemAddedToCart);
    menuDialog.exec();
}

//! v2.16: a voice transcript (or any programmatic query) re-enters the
//! same pipeline a typed launcher query takes: the local caches refresh
//! with the new needle, and the wire answer replaces the dish section
//! once it arrives.
void RestaurantListDialog::rerunSearchWith(const QString &query)
{
    m_nameFilter = query.trimmed();
    if (m_searchEdit)
        m_searchEdit->setText(m_nameFilter); // textChanged re-filters both views
    populateModelFromDb();
    populateFoodListFromDb();

    if (!NetworkManager::instance().isConnected())
        return;
    QJsonObject request;
    request[QLatin1String("command")] = QLatin1String("get_restaurants");
    request[QLatin1String("name")] = m_nameFilter;
    request[QLatin1String("type")] = m_typeFilter;
    request[QLatin1String("location")] = m_locationFilter;
    NetworkManager::instance().sendJson(request);

    if (!m_nameFilter.isEmpty()) {
        QJsonObject search;
        search[QLatin1String("command")] = QLatin1String("search_foods");
        search[QLatin1String("query")] = m_nameFilter;
        NetworkManager::instance().sendJson(search);
    }
}
