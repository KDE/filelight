#######################################################################
# SPDX-FileCopyrightText: 2008-2014 Martin Sandsmark <martin.sandsmark@kde.org>
# SPDX-FileCopyrightText: 2017-2022 Harald Sitter <sitter@kde.org>
#
# SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
#######################################################################

ecm_setup_version(${PROJECT_VERSION}
    VARIABLE_PREFIX FILELIGHT
    VERSION_HEADER version.h)

include(CheckCXXSymbolExists)
check_cxx_symbol_exists(sincos "math.h" HAVE_SINCOS)
if (HAVE_SINCOS)
    add_definitions(-DHAVE_SINCOS)
endif()

add_library(filelightInternal OBJECT
    fileTree.cpp
    directoryEntryListing.cpp
    fileCleaner.cpp
    scan.cpp
    Config.cpp
    localLister.cpp
    remoteLister.cpp
    radialMap/map.cpp
    radialMap/radialMap.cpp
    mainContext.cpp
    contextMenuContext.cpp
    fileModel.cpp
    dropperItem.cpp
    hicolor.qrc
    windowThemer.cpp
)
ecm_qt_declare_logging_category(filelightInternal
    HEADER filelight_debug.h
    IDENTIFIER FILELIGHT_LOG
    CATEGORY_NAME org.kde.filelight
    DESCRIPTION "filelight"
    EXPORT FILELIGHT
)
kconfig_target_kcfg_file(filelightInternal
    FILE filelightsettings.kcfg
    CLASS_NAME FilelightSettings
    MUTATORS
)
if (WIN32)
    target_sources(filelightInternal PRIVATE windowsWalker.cpp windowsWalker.h)
else()
    set_source_files_properties(
        dispatch/org.kde.filelight.dispatch.xml
        dispatch/org.kde.filelight.walker.xml
        PROPERTIES
            NO_NAMESPACE ON
    )
    qt_add_dbus_interface(DBUS_SRCS dispatch/org.kde.filelight.dispatch.xml org.kde.filelight.dispatch)
    qt_add_dbus_interface(DBUS_SRCS dispatch/org.kde.filelight.walker.xml org.kde.filelight.walker)

    target_sources(filelightInternal
        PRIVATE
            ${DBUS_SRCS}
            posixWalker.cpp
            dispatch.cpp
            dispatchLister.cpp
    )
    target_link_libraries(filelightInternal Qt6::Concurrent)
endif()
target_link_libraries(filelightInternal
    Qt6::Gui
    Qt6::Qml
    KF6::ConfigCore
    KF6::ConfigGui
    KF6::I18n
    KF6::KIOWidgets # Only used for KDirLister, may be able to move away from that.
    KF6::Crash
    KF6::I18nQml
    KF6::ColorScheme
    Qt6::Quick
    Qt6::QuickControls2
)
target_include_directories(filelightInternal PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/radialMap
)

add_executable(filelight main.cpp)

set(filelight_ICONS
    ${CMAKE_CURRENT_SOURCE_DIR}/../misc/16-apps-filelight.png
    ${CMAKE_CURRENT_SOURCE_DIR}/../misc/32-apps-filelight.png
    ${CMAKE_CURRENT_SOURCE_DIR}/../misc/48-apps-filelight.png
    ${CMAKE_CURRENT_SOURCE_DIR}/../misc/64-apps-filelight.png
    ${CMAKE_CURRENT_SOURCE_DIR}/../misc/128-apps-filelight.png
)
ecm_add_app_icon(filelight ICONS
    ${filelight_ICONS})

target_link_libraries(filelight
    PRIVATE
        KF6::I18n
        KF6::I18nQml
        KF6::ColorScheme
        Qt6::Quick
        Qt6::QuickControls2
        Qt6::Qml
        filelightInternal
)

ecm_add_qml_module(filelight URI org.kde.filelight
    VERSION 1.0
    GENERATE_PLUGIN_SOURCE
    OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/src/org/kde/filelight)
ecm_target_qml_sources(filelight
    SOURCES
        qml/Main.qml
        qml/OverviewPage.qml
        qml/MapPage.qml
        qml/Action.qml
        qml/AboutPage.qml
        qml/ActionMenuItem.qml
        qml/GlobalMenu.qml
        qml/SegmentShape.qml
        qml/CenterShape.qml
        qml/SettingsPage.qml
        qml/ShapeToolTip.qml
    )
# Rope in the QML types from the OBJECT library.
qt_generate_foreign_qml_types(filelightInternal filelight)
ecm_finalize_qml_module(filelight DESTINATION ${KDE_INSTALL_QMLDIR})
# Somehow qmlls doesn't find it in bin even though the qmlls.ini tells it to look there :(
add_custom_target(link_bin_org ALL
                  COMMAND ${CMAKE_COMMAND} -E create_symlink bin/org ${CMAKE_BINARY_DIR}/org)
add_dependencies(filelight link_bin_org)

if(APPLE)
    set_target_properties(filelight PROPERTIES
        MACOSX_BUNDLE_DISPLAY_NAME "Filelight"
        MACOSX_BUNDLE_BUNDLE_NAME "Filelight"
        MACOSX_BUNDLE_LONG_VERSION_STRING "Filelight ${RELEASE_SERVICE_VERSION}"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${RELEASE_SERVICE_VERSION_MAJOR}.${RELEASE_SERVICE_VERSION_MINOR}"
        MACOSX_BUNDLE_BUNDLE_VERSION "${RELEASE_SERVICE_VERSION}"
        MACOSX_BUNDLE_GUI_IDENTIFIER "org.kde.filelight"
        MACOSX_BUNDLE_COPYRIGHT "2006-2024 The Filelight Developers")

endif()

install(TARGETS filelight ${KDE_INSTALL_TARGETS_DEFAULT_ARGS})
ecm_qt_install_logging_categories(
    EXPORT FILELIGHT
    FILE filelight.categories
    DESTINATION ${KDE_INSTALL_LOGGINGCATEGORIESDIR}
)
