QT += core gui widgets network sql charts

# v2.15: the notification chimes ride on Qt Multimedia when the module
# is installed; server-only checkouts without it still build, with
# NotificationSound compiled down to a no-op (same as the CMake
# IUT_HAVE_MULTIMEDIA probe).
qtHaveModule(multimedia) {
    QT += multimedia
    DEFINES += IUT_HAVE_MULTIMEDIA
}

CONFIG   += c++17

TARGET   = iut-food-client

INCLUDEPATH += ../common ../../resources

SOURCES += \
    main.cpp \
    adminpanel.cpp \
    changepassworddialog.cpp \
    client.cpp \
    checkoutdialog.cpp \
    logindialog.cpp \
    mainwindow.cpp \
    mealplandialog.cpp \
    menudialog.cpp \
    menuitemwidget.cpp \
    networkmanager.cpp \
    notificationsound.cpp \
    ordertrackerdialog.cpp \
    profilepanel.cpp \
    restaurant.cpp \
    restaurantcard.cpp \
    restaurantdelegate.cpp \
    restaurantitemwidget.cpp \
    restaurantlistdialog.cpp \
    restaurantmodel.cpp \
    restaurantwindow.cpp \
    shoppingcart.cpp \
    shoppingcartpopup.cpp \
    thememanager.cpp \
    toast.cpp \
    ../common/databasehandler.cpp \
    ../common/demodata.cpp \
    ../common/user.cpp

HEADERS += \
    adminpanel.h \
    changepassworddialog.h \
    client.h \
    checkoutdialog.h \
    logindialog.h \
    mainwindow.h \
    mealplandialog.h \
    menudialog.h \
    menuitemwidget.h \
    networkmanager.h \
    notificationsound.h \
    ordertrackerdialog.h \
    profilepanel.h \
    restaurant.h \
    restaurantcard.h \
    restaurantdelegate.h \
    restaurantitemwidget.h \
    restaurantlistdialog.h \
    restaurantmodel.h \
    restaurantwindow.h \
    shoppingcart.h \
    shoppingcartpopup.h \
    thememanager.h \
    toast.h \
    uiformat.h \
    uiicons.h \
    ../common/databasehandler.h \
    ../common/csvwriter.h \
    ../common/demodata.h \
    ../common/datatypes.h \
    ../common/fooditem.h \
    ../common/mealplan.h \
    ../common/order.h \
    ../common/orderstatus.h \
    ../common/passwordpolicy.h \
    ../common/user.h \
    ../common/version.h

FORMS += \
    client.ui \
    checkoutdialog.ui \
    mainwindow.ui \
    menudialog.ui \
    menuitemwidget.ui \
    restaurantitemwidget.ui \
    restaurantlistdialog.ui

# Icons (WebP) and the bundled Vazirmatn typeface.
RESOURCES += ../../resources/resources.qrc
