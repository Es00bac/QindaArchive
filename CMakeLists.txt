# SPDX-License-Identifier: LGPL-3.0-or-later
cmake_minimum_required(VERSION 3.25)
project(QindaArchive VERSION 0.1.1 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
include(GNUInstallDirs)
include(CTest)

find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Qml Quick QuickControls2 Widgets Concurrent)
if(BUILD_TESTING)
    find_package(Qt6 6.8 REQUIRED COMPONENTS Test)
endif()
find_package(LibArchive 3.6 REQUIRED)
option(QINDAARCHIVE_APP "Build the QindaTK application (needs QindaTK)" ON)
if(QINDAARCHIVE_APP)
    find_package(QindaTK REQUIRED)
    find_package(QindaTKWidgets REQUIRED)
    find_package(Qt6 6.8 REQUIRED COMPONENTS DBus)
    find_package(Qt6GuiPrivate REQUIRED)
    find_package(Qt6CorePrivate REQUIRED)
    # QindaQt AppShell + global menu export (owned by gui-wm/qindaqt-desktop;
    # shipped without CMake configs, like QindaSnes9x resolves them).
    find_library(QINDAQT_APP_SHELL_LIB NAMES qindaqt_app_shell PATH_SUFFIXES qt6/qml/QindaQt/AppShell)
    find_library(QINDAQT_MENU_EXPORT_LIB NAMES qindaqt_app_shell_menu_export)
    find_library(QINDAQT_MENU_DBUSMENU_LIB NAMES qindaqt_global_menu_dbusmenu)
    find_library(QINDAQT_MENU_REGISTRAR_LIB NAMES qindaqt_global_menu_registrar)
    find_library(QINDAQT_MENU_EXPORTER_LIB NAMES qindaqt_global_menu_exporter)
    find_library(QINDAQT_MENU_OWNERSHIP_LIB NAMES qindaqt_global_menu_ownership)
    find_library(QINDAQT_MENU_PROTOCOL_LIB NAMES qindaqt_global_menu_protocol)
    find_path(QINDAQT_APP_SHELL_INCLUDE_DIR qindaqt/app_shell/application_coordinator.h)
    find_path(QINDAQT_MENU_EXPORT_INCLUDE_DIR qindaqt/app_shell/menu_export/first_party_composition.h)
    foreach(dependency IN ITEMS QINDAQT_APP_SHELL_LIB QINDAQT_MENU_EXPORT_LIB QINDAQT_MENU_DBUSMENU_LIB
            QINDAQT_MENU_REGISTRAR_LIB QINDAQT_MENU_EXPORTER_LIB QINDAQT_MENU_OWNERSHIP_LIB
            QINDAQT_MENU_PROTOCOL_LIB QINDAQT_APP_SHELL_INCLUDE_DIR QINDAQT_MENU_EXPORT_INCLUDE_DIR)
        if(NOT ${dependency})
            message(FATAL_ERROR "QindaArchive needs the QindaQt desktop's AppShell/global-menu libraries "
                                "(${dependency}). Install gui-wm/qindaqt-desktop.")
        endif()
    endforeach()
    cmake_path(GET QINDAQT_APP_SHELL_LIB PARENT_PATH QINDAQT_APP_SHELL_LIB_DIR)
endif()
qt_standard_project_setup(REQUIRES 6.8)

# --- Core: formats, detection, engines, service (QtCore only) ---------------
# AGENT-NOTE: globbed so parallel backend work only adds files; re-run cmake
# after adding a source file.
file(GLOB QINDAARCHIVE_CORE_SOURCES CONFIGURE_DEPENDS
     src/core/*.cpp src/core/*.h src/core/engines/*.cpp src/core/engines/*.h)
add_library(qindaarchive_core STATIC ${QINDAARCHIVE_CORE_SOURCES})
target_include_directories(qindaarchive_core PUBLIC src/core)
target_link_libraries(qindaarchive_core PUBLIC Qt6::Core Qt6::Concurrent LibArchive::LibArchive)
target_compile_definitions(qindaarchive_core PUBLIC QINDAARCHIVE_VERSION="${PROJECT_VERSION}")

# --- Application ---------------------------------------------------------------
if(QINDAARCHIVE_APP)
    file(GLOB QINDAARCHIVE_APP_SOURCES CONFIGURE_DEPENDS src/app/*.cpp src/app/*.h)
    list(FILTER QINDAARCHIVE_APP_SOURCES EXCLUDE REGEX ".*/main\\.cpp$")
    add_library(qindaarchive_app STATIC ${QINDAARCHIVE_APP_SOURCES})
    target_include_directories(qindaarchive_app PUBLIC src/app ${QINDAQT_APP_SHELL_INCLUDE_DIR}
                               ${QINDAQT_MENU_EXPORT_INCLUDE_DIR})
    target_link_libraries(qindaarchive_app PUBLIC qindaarchive_core Qt6::Gui Qt6::Qml Qt6::Quick
                          Qt6::Widgets Qt6::DBus Qt6::GuiPrivate Qt6::CorePrivate
                          QindaTK::qindatk QindaTK::qindatk_widgets
                          ${QINDAQT_MENU_EXPORT_LIB} ${QINDAQT_MENU_DBUSMENU_LIB} ${QINDAQT_MENU_REGISTRAR_LIB}
                          ${QINDAQT_MENU_EXPORTER_LIB} ${QINDAQT_MENU_OWNERSHIP_LIB} ${QINDAQT_MENU_PROTOCOL_LIB}
                          ${QINDAQT_APP_SHELL_LIB})
    file(GLOB QINDAARCHIVE_QML CONFIGURE_DEPENDS RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} qml/*.qml qml/*.js)
    qt_add_executable(qindaarchive src/app/main.cpp)
    target_link_libraries(qindaarchive PRIVATE qindaarchive_app Qt6::QuickControls2)
    qt_add_resources(qindaarchive ui PREFIX / FILES ${QINDAARCHIVE_QML})
    # libqindaqt_app_shell.so lives in the QindaQt.AppShell QML module directory.
    set_target_properties(qindaarchive PROPERTIES INSTALL_RPATH "${QINDAQT_APP_SHELL_LIB_DIR}")
    install(TARGETS qindaarchive RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    install(FILES packaging/org.qinda.QindaArchive.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
    install(FILES packaging/qindaarchive.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
    install(FILES packaging/org.qinda.QindaArchive.metainfo.xml DESTINATION ${CMAKE_INSTALL_DATADIR}/metainfo)
    install(FILES packaging/servicemenus/qindaarchive-servicemenu.desktop
                  packaging/servicemenus/qindaarchive-compress-servicemenu.desktop
            DESTINATION ${CMAKE_INSTALL_DATADIR}/kio/servicemenus)
    install(FILES README.md docs/formats.md DESTINATION ${CMAKE_INSTALL_DOCDIR})
endif()

# --- Tests ---------------------------------------------------------------------
if(BUILD_TESTING)
    file(GLOB QINDAARCHIVE_CORE_TESTS CONFIGURE_DEPENDS tests/tst_*.cpp)
    foreach(test_source ${QINDAARCHIVE_CORE_TESTS})
        get_filename_component(test_name ${test_source} NAME_WE)
        add_executable(${test_name} ${test_source} tests/test_support.cpp tests/test_support.h)
        target_include_directories(${test_name} PRIVATE tests)
        target_link_libraries(${test_name} PRIVATE qindaarchive_core Qt6::Test)
        if(QINDAARCHIVE_APP AND test_name MATCHES "^tst_app")
            target_link_libraries(${test_name} PRIVATE qindaarchive_app Qt6::QuickControls2)
            qt_add_resources(${test_name} ui PREFIX / FILES ${QINDAARCHIVE_QML})
        endif()
        add_test(NAME ${test_name} COMMAND ${test_name})
        set_tests_properties(${test_name} PROPERTIES TIMEOUT 300
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software")
    endforeach()
endif()
