cmake_minimum_required(VERSION 3.16)

# The release version lives in src/common/version.h and is parsed here so
# the executables, the About dialog and the release artifacts all quote
# the same number.  Bumping a release now means editing version.h only.
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/src/common/version.h" IUT_FOOD_VERSION_H)
string(REGEX MATCH "#define IUT_FOOD_VERSION \"([0-9]+\\.[0-9]+\\.[0-9]+)\""
    IUT_FOOD_VERSION_MATCH "${IUT_FOOD_VERSION_H}")
if(NOT IUT_FOOD_VERSION_MATCH)
    message(FATAL_ERROR "Cannot parse IUT_FOOD_VERSION from src/common/version.h")
endif()
set(IUT_FOOD_VERSION "${CMAKE_MATCH_1}")
message(STATUS "IUT-Food version: ${IUT_FOOD_VERSION}")

project(IUT-Food
    VERSION ${IUT_FOOD_VERSION}
    DESCRIPTION "Campus food-ordering system built with Qt"
    LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTORCC ON)

# Qt 6 first, Qt 5.15 as a fallback.
find_package(QT NAMES Qt6 Qt5 REQUIRED COMPONENTS Core Gui Widgets Network Sql Charts)
find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Core Gui Widgets Network Sql Charts)

# v2.15: the notification chimes need Qt Multimedia, but the
# server-only container image builds without it - so the client links
# the module when it exists and NotificationSound stays silent when it
# does not (IUT_HAVE_MULTIMEDIA guards the audio path).
find_package(Qt${QT_VERSION_MAJOR} QUIET COMPONENTS Multimedia)
if (TARGET Qt${QT_VERSION_MAJOR}::Multimedia)
    set(IUT_HAVE_MULTIMEDIA ON)
else()
    set(IUT_HAVE_MULTIMEDIA OFF)
endif()
message(STATUS "Notification chimes (Qt Multimedia): ${IUT_HAVE_MULTIMEDIA}")

# ----------------------------------------------------------------------
# v2.16: the kitchen voice search transcribes locally with whisper.cpp.
# The library is fetched pinned to the v1.9.6 release tarball (hash
# below) and linked statically into the client.  The feature stays a
# desktop one: the Android cross-build and any configure without Qt
# Multimedia compile it out, so the APK and the server-only container
# pipelines are exactly what 2.15 shipped.
# ----------------------------------------------------------------------
option(IUT_ENABLE_VOICE_SEARCH "Build the desktop voice-search feature (whisper.cpp)" ON)
set(IUT_HAVE_VOICE_SEARCH OFF)
if (IUT_ENABLE_VOICE_SEARCH AND NOT ANDROID AND TARGET Qt${QT_VERSION_MAJOR}::Multimedia)
    include(FetchContent)
    # These must be CACHE variables forced in: whisper.cpp's tree predates
    # CMP0077, so its option() calls CLEAR plain normal variables back to
    # the defaults - which made MSVC build whisper.dll (a runtime DLL the
    # app cannot stage) and kept ggml's OpenMP runtime alive.  Forcing the
    # cache is policy-proof: static whisper + ggml with its std::thread
    # pool, zero extra runtime DLLs on every platform.
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
    set(WHISPER_BUILD_IS_DEV OFF CACHE BOOL "" FORCE)
    set(GGML_OPENMP OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(whispercpp
        URL https://github.com/ggml-org/whisper.cpp/archive/refs/tags/v1.9.6.tar.gz
        URL_HASH SHA256=7ab15dc88022d2425ad94dcffd8abbf1b6d7018089b4e48d6b40780738e0b445)
    FetchContent_MakeAvailable(whispercpp)
    set(IUT_HAVE_VOICE_SEARCH ON)
endif()
message(STATUS "Kitchen voice search (whisper.cpp): ${IUT_HAVE_VOICE_SEARCH}")

# ----------------------------------------------------------------------
# Shared data layer used by both executables
# ----------------------------------------------------------------------
add_library(iutfood_core STATIC
    src/common/databasehandler.cpp
    src/common/demodata.cpp
    src/common/user.cpp
    src/common/databasehandler.h
    src/common/demodata.h
    src/common/datatypes.h
    src/common/fooditem.h
    src/common/version.h
    src/common/auditlog.h
    src/common/backupmanager.cpp
    src/common/backupmanager.h
    src/common/logger.h
    src/common/order.h
    src/common/orderstatus.h
    src/common/passwordpolicy.h
    src/common/user.h
)
target_include_directories(iutfood_core PUBLIC src/common)
target_link_libraries(iutfood_core
    PUBLIC
        Qt${QT_VERSION_MAJOR}::Core
        Qt${QT_VERSION_MAJOR}::Sql)

# ----------------------------------------------------------------------
# Client GUI library (everything except the entry point)
# ----------------------------------------------------------------------
set(IUT_CLIENT_LIB_SOURCES
    src/client/mainwindow.cpp    src/client/mainwindow.h    src/client/mainwindow.ui
    src/client/logindialog.cpp   src/client/logindialog.h
    src/client/client.cpp        src/client/client.h        src/client/client.ui
    src/client/profilepanel.cpp  src/client/profilepanel.h
    src/client/restaurant.cpp    src/client/restaurant.h
    src/client/restaurantcard.cpp src/client/restaurantcard.h
    src/client/restaurantwindow.cpp src/client/restaurantwindow.h
    src/client/adminpanel.cpp    src/client/adminpanel.h
    src/client/changepassworddialog.cpp src/client/changepassworddialog.h
    src/client/networkmanager.cpp src/client/networkmanager.h
    src/client/shoppingcart.cpp  src/client/shoppingcart.h
    src/client/shoppingcartpopup.cpp src/client/shoppingcartpopup.h
    src/client/checkoutdialog.cpp src/client/checkoutdialog.h src/client/checkoutdialog.ui
    src/client/menudialog.cpp    src/client/menudialog.h    src/client/menudialog.ui
    src/client/mealplandialog.cpp src/client/mealplandialog.h
    src/client/menuitemwidget.cpp src/client/menuitemwidget.h src/client/menuitemwidget.ui
    src/client/ordertrackerdialog.cpp src/client/ordertrackerdialog.h
    src/client/restaurantlistdialog.cpp src/client/restaurantlistdialog.h src/client/restaurantlistdialog.ui
    src/client/restaurantmodel.cpp src/client/restaurantmodel.h
    src/client/restaurantdelegate.cpp src/client/restaurantdelegate.h
    src/client/restaurantitemwidget.cpp src/client/restaurantitemwidget.h src/client/restaurantitemwidget.ui
    src/client/notificationsound.cpp src/client/notificationsound.h
    src/client/thememanager.cpp  src/client/thememanager.h
    src/client/toast.cpp         src/client/toast.h
    src/client/uiformat.h
    src/client/uiicons.h
)

if (IUT_HAVE_VOICE_SEARCH)
    # The voice-search engine lives in its own static library so the
    # plumbing test suite can link it without dragging Qt Multimedia
    # (and its runtime DLL chain) into a GUI-less test binary - the
    # Windows loader refuses such an import list with 0xc0000135.
    # The dialog stays with the client, which also links Multimedia.
    add_library(iutfood_voice STATIC
        src/client/voicesearchengine.cpp src/client/voicesearchengine.h)
    target_include_directories(iutfood_voice PUBLIC src/client)
    target_compile_definitions(iutfood_voice PUBLIC IUT_HAVE_VOICE_SEARCH)
    target_link_libraries(iutfood_voice
        PUBLIC
            Qt${QT_VERSION_MAJOR}::Core
            Qt${QT_VERSION_MAJOR}::Network
            whisper)
endif()

if (IUT_HAVE_VOICE_SEARCH)
    list(APPEND IUT_CLIENT_LIB_SOURCES
        src/client/voicesearchdialog.cpp src/client/voicesearchdialog.h)
endif()

add_library(iutfood_client STATIC ${IUT_CLIENT_LIB_SOURCES})
target_include_directories(iutfood_client PUBLIC src/client)
target_link_libraries(iutfood_client
    PUBLIC
        iutfood_core
        Qt${QT_VERSION_MAJOR}::Widgets
        Qt${QT_VERSION_MAJOR}::Network
        Qt${QT_VERSION_MAJOR}::Charts)

if (IUT_HAVE_MULTIMEDIA)
    target_compile_definitions(iutfood_client PUBLIC IUT_HAVE_MULTIMEDIA)
    target_link_libraries(iutfood_client PUBLIC Qt${QT_VERSION_MAJOR}::Multimedia)
endif()

if (IUT_HAVE_VOICE_SEARCH)
    target_compile_definitions(iutfood_client PUBLIC IUT_HAVE_VOICE_SEARCH)
    # The engine (whisper + ggml, static) travels through iutfood_voice;
    # the dialog's capture layer brings Qt Multimedia on top.
    target_link_libraries(iutfood_client PUBLIC iutfood_voice)
endif()

# ----------------------------------------------------------------------
# Client (GUI application).  AUTORCC compiles the qrc (icons + bundled
# fonts) directly into the binary.  On Qt 6 the target is created with
# qt_add_executable, which carries the Android APK machinery; on the
# Qt 5.15 fallback plain add_executable keeps the same desktop flags.
# ----------------------------------------------------------------------
if(QT_VERSION_MAJOR EQUAL 6)
    qt_add_executable(iut-food-client WIN32 MACOSX_BUNDLE
        src/client/main.cpp
        resources/resources.qrc)
else()
    add_executable(iut-food-client WIN32 MACOSX_BUNDLE
        src/client/main.cpp
        resources/resources.qrc)
endif()
target_link_libraries(iut-food-client PRIVATE iutfood_client)

if(ANDROID)
    # NOTE on the package id: the Android kit this project can cross-build
    # with is Qt 6.6 (the newest release that still ships Android binaries
    # on the qtsdkrepository channel), and 6.6 ignores
    # QT_ANDROID_PACKAGE_NAME / QT_ANDROID_APP_NAME - the generated
    # manifest keeps the default id org.qtproject.example.iut_food_client.
    # That default is what v2.8..v2.16.x actually shipped and what every
    # installed user's phone knows, so it is the package id on purpose:
    # changing it now would make Android treat the update as a different
    # app and force a manual uninstall.  QT_ANDROID_PACKAGE_SOURCE_DIR
    # (the launcher icons) DOES apply on 6.6.
    set_target_properties(iut-food-client PROPERTIES
        QT_ANDROID_PACKAGE_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/packaging/android"
        QT_ANDROID_MIN_SDK_VERSION 26
        QT_ANDROID_TARGET_SDK_VERSION 34)
endif()

# ----------------------------------------------------------------------
# Server library (everything except the entry point) - also linked by
# the TLS test suite so tests can run a real server in-process.
# The server is a desktop artifact; Android builds ship the client only.
# ----------------------------------------------------------------------
if(NOT ANDROID)
add_library(iutfood_server STATIC
    src/server/server.cpp            src/server/server.h
    src/server/connectionhandler.cpp src/server/connectionhandler.h
)
target_include_directories(iutfood_server PUBLIC src/server)
target_link_libraries(iutfood_server
    PUBLIC
        iutfood_core
        Qt${QT_VERSION_MAJOR}::Network)

# ----------------------------------------------------------------------
# Server (console application)
# ----------------------------------------------------------------------
add_executable(iut-food-server
    src/server/main.cpp
)
target_link_libraries(iut-food-server PRIVATE iutfood_server)

# ----------------------------------------------------------------------
# Optional screenshot driver (not built by default): drives every window
# offscreen and saves PNG captures for the documentation.
#   cmake --build build --target iut-screenshot-driver
# ----------------------------------------------------------------------
add_executable(iut-screenshot-driver EXCLUDE_FROM_ALL
    scripts/screenshot_driver.cpp
    resources/resources.qrc)
target_link_libraries(iut-screenshot-driver PRIVATE iutfood_client)
endif() # NOT ANDROID (server + screenshot driver)

source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}/src" PREFIX "Source Files" FILES
    ${CMAKE_CURRENT_SOURCE_DIR}/src/client/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/client/*.h)

if(NOT ANDROID)
install(TARGETS iut-food-client iut-food-server
        BUNDLE  DESTINATION .
        RUNTIME DESTINATION bin)
endif()

# ----------------------------------------------------------------------
# Branding: the app icon ships inside every binary where the platform
# supports it.  Windows compiles a multi-resolution .ico resource into
# both executables (Explorer, taskbar, shortcuts); macOS bundles the
# .icns into the .app Resources and points CFBundleIconFile at it, so
# macdeployqt -dmg carries it into the DMG.  Linux/Android icons are
# installed by scripts/package_deb.sh and the packaging/android res
# tree respectively (regenerate everything: scripts/make_brand_assets.py).
# ----------------------------------------------------------------------
if(WIN32)
    # Embed the brand icon into both executables.  The .rc is configured
    # into the build tree and the .ico lands right beside it, so the .rc
    # can carry a plain relative filename: rc.exe parses "\a" inside an
    # absolute backslash path as a bell escape (RC2135 file not found).
    configure_file("${CMAKE_CURRENT_SOURCE_DIR}/packaging/windows/app.rc.in"
                   "${CMAKE_CURRENT_BINARY_DIR}/app.rc" @ONLY)
    configure_file("${CMAKE_CURRENT_SOURCE_DIR}/packaging/windows/iut-food.ico"
                   "${CMAKE_CURRENT_BINARY_DIR}/iut-food.ico" COPYONLY)
    target_sources(iut-food-client PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/app.rc")
    target_sources(iut-food-server PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/app.rc")
endif()
if(APPLE)
    set_target_properties(iut-food-client PROPERTIES
        MACOSX_BUNDLE_ICON_FILE "iut-food.icns")
    target_sources(iut-food-client PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/packaging/macos/iut-food.icns")
    set_source_files_properties(
        "${CMAKE_CURRENT_SOURCE_DIR}/packaging/macos/iut-food.icns" PROPERTIES
        MACOSX_PACKAGE_LOCATION Resources)
endif()

# ----------------------------------------------------------------------
# Unit tests (Qt Test).  Run with:  ctest --test-dir build
# The Qt Test module is optional: a Qt SDK without it simply skips this
# section instead of failing the whole configure step.  The android
# cross-build skips them too: the arm64 binaries could never run on the
# host and the server library they exercise is desktop-only.
# ----------------------------------------------------------------------
find_package(Qt${QT_VERSION_MAJOR} QUIET COMPONENTS Test)

if (Qt${QT_VERSION_MAJOR}Test_FOUND AND NOT ANDROID)
    enable_testing()

    set(IUT_TEST_SUITES
        passwordhasher_tests
        ratelimiter_tests
        loginthrottle_tests
        session_tests
        wallet_tests
        coupon_tests
        foodsearch_tests
        orders_tests
        mealplan_tests
        users_tests
        tls_tests
        logger_tests
        backup_tests
        audit_tests
        metrics_tests
        csv_tests
        handshake_tests
        chatroom_tests
        accountsecurity_tests
        refund_tests
        validation_tests
        checkoutpreview_tests)

    # v2.16: the voice-search plumbing suite only exists when the
    # feature itself is on (it links the client library and whisper).
    if (IUT_HAVE_VOICE_SEARCH)
        list(APPEND IUT_TEST_SUITES voicesearch_tests)
    endif()

    foreach(suite IN LISTS IUT_TEST_SUITES)
        add_executable(${suite} tests/${suite}.cpp)
        target_link_libraries(${suite} PRIVATE iutfood_core Qt${QT_VERSION_MAJOR}::Test)
        add_test(NAME ${suite} COMMAND ${suite})
    endforeach()

    # Headless widget test: link the actual dialog from the client library.
    target_link_libraries(checkoutpreview_tests PRIVATE iutfood_client)
    set_tests_properties(checkoutpreview_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    # The TLS suite boots a real server in-process: link it against the
    # server library and point it at the bundled test certificate.
    target_link_libraries(tls_tests PRIVATE iutfood_server
        Qt${QT_VERSION_MAJOR}::Network)
    target_compile_definitions(tls_tests PRIVATE
        IUT_TEST_CERT_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/certs")

    # The v2.7 metrics + handshake suites also boot the real server
    # (plain TCP, ephemeral ports) to pin the wire behaviour.  The
    # v2.13 chatroom suite does the same with three concurrent
    # sessions, because its whole point is who hears what on the wire.
    target_link_libraries(metrics_tests PRIVATE iutfood_server
        Qt${QT_VERSION_MAJOR}::Network)
    target_link_libraries(handshake_tests PRIVATE iutfood_server
        Qt${QT_VERSION_MAJOR}::Network)
    target_link_libraries(chatroom_tests PRIVATE iutfood_server
        Qt${QT_VERSION_MAJOR}::Network)
    # v2.18: account-state enforcement (moderation revokes live sessions,
    # out-of-band blocks bite on the next request) is wire behaviour too.
    target_link_libraries(accountsecurity_tests PRIVATE iutfood_server
        Qt${QT_VERSION_MAJOR}::Network)

    # v2.18: the server's command-line contract (port validation,
    # --no-demo-data, the first-admin bootstrap, the demo-credential
    # warning) lives in src/server/main.cpp, outside every library above,
    # so it is exercised against the real binary by a Python driver.
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if (Python3_Interpreter_FOUND)
        add_test(NAME server_cli_tests
                 COMMAND Python3::Interpreter
                         ${CMAKE_CURRENT_SOURCE_DIR}/scripts/server_cli_test.py
                         --server $<TARGET_FILE:iut-food-server>)
    endif()

    # The v2.16 voice-search suite exercises the client library's engine
    # (WAV decode, normalization, snapping, no-model failure path) via
    # the lean iutfood_voice library - Core/Network/Test only, no
    # Multimedia DLL chain in the test binary.
    if (IUT_HAVE_VOICE_SEARCH)
        target_link_libraries(voicesearch_tests PRIVATE iutfood_voice)
    endif()
else()
    message(STATUS "Qt Test not found - unit tests will not be built")
endif()
