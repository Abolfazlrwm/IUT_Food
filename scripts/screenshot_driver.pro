# qmake build of the documentation screenshot driver (the CMake target
# `iut-screenshot-driver` builds the same thing).  It links every client
# window and grabs them offscreen:
#
#   qmake scripts/screenshot_driver.pro && make
#   QT_QPA_PLATFORM=offscreen ./iut-screenshot-driver ./shots
QT += core gui widgets network sql charts
CONFIG += c++17 console
CONFIG -= app_bundle
TARGET = iut-screenshot-driver

CLIENT = $$PWD/../src/client
COMMON = $$PWD/../src/common
INCLUDEPATH += $$CLIENT $$COMMON $$PWD/../resources

SOURCES += \
    $$PWD/screenshot_driver.cpp \
    $$CLIENT/adminpanel.cpp \
    $$CLIENT/client.cpp \
    $$CLIENT/checkoutdialog.cpp \
    $$CLIENT/logindialog.cpp \
    $$CLIENT/mainwindow.cpp \
    $$CLIENT/mealplandialog.cpp \
    $$CLIENT/menudialog.cpp \
    $$CLIENT/menuitemwidget.cpp \
    $$CLIENT/networkmanager.cpp \
    $$CLIENT/notificationsound.cpp \
    $$CLIENT/ordertrackerdialog.cpp \
    $$CLIENT/profilepanel.cpp \
    $$CLIENT/restaurant.cpp \
    $$CLIENT/restaurantcard.cpp \
    $$CLIENT/restaurantdelegate.cpp \
    $$CLIENT/restaurantitemwidget.cpp \
    $$CLIENT/restaurantlistdialog.cpp \
    $$CLIENT/restaurantmodel.cpp \
    $$CLIENT/restaurantwindow.cpp \
    $$CLIENT/shoppingcart.cpp \
    $$CLIENT/shoppingcartpopup.cpp \
    $$CLIENT/thememanager.cpp \
    $$CLIENT/toast.cpp \
    $$COMMON/databasehandler.cpp \
    $$COMMON/demodata.cpp \
    $$COMMON/user.cpp

HEADERS += \
    $$CLIENT/adminpanel.h \
    $$CLIENT/client.h \
    $$CLIENT/checkoutdialog.h \
    $$CLIENT/logindialog.h \
    $$CLIENT/mainwindow.h \
    $$CLIENT/mealplandialog.h \
    $$CLIENT/menudialog.h \
    $$CLIENT/menuitemwidget.h \
    $$CLIENT/networkmanager.h \
    $$CLIENT/notificationsound.h \
    $$CLIENT/ordertrackerdialog.h \
    $$CLIENT/profilepanel.h \
    $$CLIENT/restaurant.h \
    $$CLIENT/restaurantcard.h \
    $$CLIENT/restaurantdelegate.h \
    $$CLIENT/restaurantitemwidget.h \
    $$CLIENT/restaurantlistdialog.h \
    $$CLIENT/restaurantmodel.h \
    $$CLIENT/restaurantwindow.h \
    $$CLIENT/shoppingcart.h \
    $$CLIENT/shoppingcartpopup.h \
    $$CLIENT/thememanager.h \
    $$CLIENT/toast.h \
    $$CLIENT/uiformat.h \
    $$CLIENT/uiicons.h \
    $$COMMON/databasehandler.h \
    $$COMMON/user.h

FORMS += \
    $$CLIENT/client.ui \
    $$CLIENT/checkoutdialog.ui \
    $$CLIENT/mainwindow.ui \
    $$CLIENT/menudialog.ui \
    $$CLIENT/menuitemwidget.ui \
    $$CLIENT/restaurantitemwidget.ui \
    $$CLIENT/restaurantlistdialog.ui

RESOURCES += $$PWD/../resources/resources.qrc
