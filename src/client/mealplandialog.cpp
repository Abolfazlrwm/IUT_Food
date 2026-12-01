#include "mealplandialog.h"
#include "databasehandler.h"
#include "mealplan.h"

#include <QBrush>
#include <QColor>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QSqlQuery>
#include <QTableWidget>
#include <QVBoxLayout>

MealPlanDialog::MealPlanDialog(int restaurantId, QWidget *parent)
    : MealPlanDialog(restaurantId, true, QString(), parent)
{
}

MealPlanDialog *MealPlanDialog::viewer(int restaurantId, const QString &restaurantName,
                                       QWidget *parent)
{
    return new MealPlanDialog(restaurantId, false, restaurantName, parent);
}

MealPlanDialog::MealPlanDialog(int restaurantId, bool editable,
                               const QString &restaurantName, QWidget *parent)
    : QDialog(parent), m_restaurantId(restaurantId), m_editable(editable)
{
    setLayoutDirection(Qt::RightToLeft);
    setModal(true);

    auto *layout = new QVBoxLayout(this);

    const QString title = m_editable
        ? QStringLiteral("برنامه هفتگی منو")
        : QStringLiteral("برنامه هفتگی %1").arg(restaurantName);
    auto *caption = new QLabel(title, this);
    caption->setStyleSheet(QStringLiteral("font-weight: bold; font-size: 15px;"));
    layout->addWidget(caption);

    if (m_editable) {
        auto *hint = new QLabel(
            QStringLiteral("برای هر روز، غذاها را تیک بزنید. غذایی که تیک نخورده باشد "
                           "آن روز پخته نمی‌شود و رزرو برای آن روز پذیرفته نمی‌شود."),
            this);
        hint->setWordWrap(true);
        layout->addWidget(hint);
    } else {
        auto *hint = new QLabel(
            QStringLiteral("این رستوران غذاهای هر روز هفته را این‌جا اعلام می‌کند؛ "
                           "رزرو سفارش فقط برای روزهایی که غذا دارند پذیرفته می‌شود."),
            this);
        hint->setWordWrap(true);
        layout->addWidget(hint);
    }

    const QStringList days = MealPlan::dayNames();
    m_grid = new QTableWidget(0, days.size() + 1, this);
    m_grid->setHorizontalHeaderLabels(QStringList() << QStringLiteral("غذا") << days);
    m_grid->verticalHeader()->setVisible(false);
    m_grid->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_grid->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_grid->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    layout->addWidget(m_grid, 1);

    buildGrid();

    if (m_editable) {
        auto *buttons = new QHBoxLayout;
        auto *save = new QPushButton(QStringLiteral("ذخیره برنامه"), this);
        auto *cancel = new QPushButton(QStringLiteral("انصراف"), this);
        buttons->addStretch(1);
        buttons->addWidget(save);
        buttons->addWidget(cancel);
        layout->addLayout(buttons);
        connect(save, &QPushButton::clicked, this, &MealPlanDialog::onSave);
        connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    } else {
        auto *close = new QPushButton(QStringLiteral("بستن"), this);
        connect(close, &QPushButton::clicked, this, &QDialog::reject);
        layout->addWidget(close, 0, Qt::AlignLeft);
    }

    loadPlan();

    resize(680, 480);
}

void MealPlanDialog::buildGrid()
{
    const QVector<FoodItem> menu =
        DataBaseHandler::instance().getMenuForRestaurant(m_restaurantId);
    for (const FoodItem &food : menu) {
        const int row = m_grid->rowCount();
        m_grid->insertRow(row);
        auto *nameItem = new QTableWidgetItem(food.name);
        nameItem->setData(Qt::UserRole, food.id);
        m_grid->setItem(row, 0, nameItem);
        for (int day = 0; day < 7; ++day) {
            auto *cell = new QTableWidgetItem();
            if (m_editable) {
                cell->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable
                               | Qt::ItemIsUserCheckable);
                cell->setCheckState(Qt::Unchecked);
            } else {
                // Read-only mode renders the tick as text: a checkbox
                // that only LOOKS toggleable would be a lie.
                cell->setFlags(Qt::ItemIsEnabled);
                cell->setTextAlignment(Qt::AlignCenter);
            }
            m_grid->setItem(row, day + 1, cell);
        }
    }
    if (!m_editable) {
        m_grid->setSelectionMode(QAbstractItemView::NoSelection);
        m_grid->setFocusPolicy(Qt::NoFocus);
    }
}

void MealPlanDialog::loadPlan()
{
    QSqlQuery plan = DataBaseHandler::instance().getMealPlan(m_restaurantId);
    while (plan.next()) {
        const int foodId = plan.value(QStringLiteral("food_id")).toInt();
        const int weekday = plan.value(QStringLiteral("weekday")).toInt();
        for (int row = 0; row < m_grid->rowCount(); ++row) {
            if (m_grid->item(row, 0)->data(Qt::UserRole).toInt() == foodId) {
                if (auto *cell = m_grid->item(row, weekday + 1)) {
                    if (m_editable)
                        cell->setCheckState(Qt::Checked);
                    else {
                        cell->setText(QStringLiteral("پخته می‌شود"));
                        cell->setForeground(QBrush(QColor(0x1e, 0x9e, 0x5b)));
                    }
                }
                break;
            }
        }
    }
    if (!DataBaseHandler::instance().hasMealPlan(m_restaurantId))
        m_grid->setEnabled(false);
}

void MealPlanDialog::onSave()
{
    QHash<int, QList<int>> plan;
    for (int row = 0; row < m_grid->rowCount(); ++row) {
        const int foodId = m_grid->item(row, 0)->data(Qt::UserRole).toInt();
        for (int day = 0; day < 7; ++day) {
            if (auto *cell = m_grid->item(row, day + 1);
                cell && cell->checkState() == Qt::Checked)
                plan[day].append(foodId);
        }
    }

    if (DataBaseHandler::instance().replaceMealPlan(m_restaurantId, plan))
        accept();
    else
        QMessageBox::warning(this, QStringLiteral("خطا"),
                             QStringLiteral("ذخیره برنامه هفتگی ناموفق بود؛ دوباره تلاش کنید."));
}
