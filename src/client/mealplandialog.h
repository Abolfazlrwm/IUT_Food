#ifndef MEALPLANDIALOG_H
#define MEALPLANDIALOG_H

#include <QDialog>
#include <QHash>
#include <QList>

class QTableWidget;

//! The weekly meal plan, as one grid: rows are the dishes of the menu,
//! columns are the seven weekdays (0=شنبه .. 6=جمعه), and a ticked
//! cell means "the kitchen serves this dish on this day".
//!
//! Two modes share the same grid:
//!  - Editor (restaurant owner): the ticks are editable and the Save
//!    button replaces the whole plan in one transaction.
//!  - Viewer (customer): the ticks are read-only, plus a hint that
//!    scheduled reservations are only honoured for ticked days.
class MealPlanDialog : public QDialog
{
    Q_OBJECT

public:
    //! Owner mode: editable ticks + Save.
    MealPlanDialog(int restaurantId, QWidget *parent = nullptr);
    //! Customer mode: read-only ticks.
    static MealPlanDialog *viewer(int restaurantId, const QString &restaurantName,
                                  QWidget *parent = nullptr);

private slots:
    void onSave();

private:
    MealPlanDialog(int restaurantId, bool editable, const QString &restaurantName,
                   QWidget *parent);
    void buildGrid();
    void loadPlan();

    int m_restaurantId;
    bool m_editable = false;
    QTableWidget *m_grid = nullptr;
};

#endif // MEALPLANDIALOG_H
