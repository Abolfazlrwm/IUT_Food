#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>

class Client;
class AdminPanel;
class RestaurantWindow;
class Restaurant;

namespace Ui {
class MainWindow;
}

//! Entry launcher: routes to the customer area, the restaurant dashboard
//! or the networked admin panel.
class MainWindow : public QMainWindow
{
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

private slots:
    // Deliberately NOT named on_<object>_<signal>: every launcher button
    // is connected explicitly.  The v2.17 redesign overwrote the buttons'
    // objectName for styling, which silently broke Qt's name-based
    // auto-connection and left the customer/restaurant buttons dead.
    void openCustomerArea();
    void openRestaurantArea();
    void showAdminLoginDialog();

private:
    Ui::MainWindow *ui;

    Client *m_clientWindow = nullptr;
    AdminPanel *m_adminWindow = nullptr;
    RestaurantWindow *m_restaurantWindow = nullptr;
    Restaurant *m_restaurant = nullptr;
};

#endif // MAINWINDOW_H
