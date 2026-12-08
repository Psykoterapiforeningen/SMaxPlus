cmake_minimum_required(VERSION 3.24)

project(SMaxPlus
    VERSION 1.0.0
    DESCRIPTION "KDE Kirigami mathematical notebook powered by Maxima and Gnuplot"
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(GNUInstallDirs)
include(CTest)

find_package(Qt6 6.6 REQUIRED COMPONENTS
    Core
    Gui
    Widgets
    Qml
    Quick
    QuickControls2
    QuickDialogs2
    Svg
    PrintSupport
)

find_package(KF6CoreAddons 6.0 REQUIRED)
find_package(KF6I18n 6.0 REQUIRED)
find_package(KF6Config 6.0 REQUIRED)
find_package(KF6IconThemes 6.0 REQUIRED)
find_package(KF6Kirigami 6.0 REQUIRED)
find_package(KF6SyntaxHighlighting 6.0 REQUIRED)

qt_standard_project_setup(REQUIRES 6.6)
if(COMMAND qt_policy)
    qt_policy(SET QTP0004 NEW)
endif()

add_library(smaxplus_core STATIC
    src/app/AppSettings.h
    src/app/AppSettings.cpp
    src/app/CellModel.h
    src/app/CellModel.cpp
    src/app/NotebookDocument.h
    src/app/NotebookDocument.cpp
    src/app/NotebookSerializer.h
    src/app/NotebookSerializer.cpp
    src/app/NotebookExporter.h
    src/app/NotebookExporter.cpp
    src/app/WorkspaceManager.h
    src/app/WorkspaceManager.cpp
    src/engine/MaximaSession.h
    src/engine/MaximaSession.cpp
    src/engine/MaximaReference.h
    src/engine/MaximaReference.cpp
    src/engine/GnuplotEngine.h
    src/engine/GnuplotEngine.cpp
    src/math/MathAst.h
    src/math/LatexParser.h
    src/math/LatexParser.cpp
    src/math/MathFormulaItem.h
    src/math/MathFormulaItem.cpp
)

target_include_directories(smaxplus_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(smaxplus_core PUBLIC
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::Qml
    Qt6::Quick
    Qt6::QuickControls2
    Qt6::Svg
    Qt6::PrintSupport
    KF6::CoreAddons
    KF6::I18n
    KF6::I18nQml
    KF6::ConfigCore
    KF6::IconThemes
    KF6::Kirigami
    KF6::SyntaxHighlighting
)

qt_add_executable(smaxplus
    src/main.cpp
)

set(SMAX_QML_FILES
    src/qml/Main.qml
    src/qml/NotebookPage.qml
    src/qml/MathCellCard.qml
    src/qml/PlotCellCard.qml
    src/qml/MarkdownCellCard.qml
    src/qml/DockPanel.qml
    src/qml/PaletteView.qml
    src/qml/OutlineView.qml
    src/qml/PlotWorkbenchView.qml
    src/qml/SymbolsView.qml
    src/qml/ReferenceView.qml
    src/qml/GuidePage.qml
    src/qml/SettingsDialog.qml
)
foreach(qml_file IN LISTS SMAX_QML_FILES)
    get_filename_component(qml_name "${qml_file}" NAME)
    set_source_files_properties("${qml_file}" PROPERTIES QT_RESOURCE_ALIAS "${qml_name}")
endforeach()

qt_add_qml_module(smaxplus
    URI dk.insanitysmp.smaxplus
    VERSION 1.0
    RESOURCE_PREFIX /qt/qml
    QML_FILES ${SMAX_QML_FILES}
    RESOURCES
        icons/dk.insanitysmp.smaxplus.svg
)

target_link_libraries(smaxplus PRIVATE
    smaxplus_core
    Qt6::QuickDialogs2
)

if(WIN32)
    set_target_properties(smaxplus PROPERTIES WIN32_EXECUTABLE TRUE)
endif()

install(TARGETS smaxplus
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)

install(FILES dk.insanitysmp.smaxplus.desktop
    DESTINATION ${CMAKE_INSTALL_DATADIR}/applications
)

install(FILES dk.insanitysmp.smaxplus.metainfo.xml
    DESTINATION ${CMAKE_INSTALL_DATADIR}/metainfo
)

install(FILES icons/dk.insanitysmp.smaxplus.svg
    DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps
)

if(BUILD_TESTING)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    add_subdirectory(tests)
endif()
