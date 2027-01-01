cmake_minimum_required(VERSION 3.24)

project(SMaxPlus
    VERSION 1.0.0
    DESCRIPTION "Mathematical notebook powered by Maxima and Gnuplot"
    LANGUAGES C CXX
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Avoid emitting R_*_COPY relocations on Linux so binaries built on distros
# without Qt's no-direct-extern-access (e.g. Ubuntu) still run on distros whose
# Qt6 libraries require GNU_PROPERTY_1_NEEDED_INDIRECT_EXTERN_ACCESS (e.g. Arch).
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    include(CheckCXXCompilerFlag)
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        check_cxx_compiler_flag("-mno-direct-extern-access" SMAX_HAS_NO_DIRECT_EXTERN_ACCESS)
        if(SMAX_HAS_NO_DIRECT_EXTERN_ACCESS)
            add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-mno-direct-extern-access>)
        endif()
    elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        check_cxx_compiler_flag("-fno-direct-access-external-data" SMAX_HAS_NO_DIRECT_ACCESS_EXTERNAL_DATA)
        if(SMAX_HAS_NO_DIRECT_ACCESS_EXTERNAL_DATA)
            add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-fno-direct-access-external-data>)
        endif()
    endif()
endif()

include(GNUInstallDirs)
include(CTest)

find_package(Qt6 6.6 REQUIRED COMPONENTS
    Core
    Concurrent
    Gui
    Network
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

include(cmake/BundleLua.cmake)

add_library(smaxplus_core STATIC
    src/app/AppSettings.h
    src/app/AppSettings.cpp
    src/app/ToolInstaller.h
    src/app/ToolInstaller.cpp
    src/app/ToolPackageInstaller.h
    src/app/ToolPackageInstaller.cpp
    src/app/CellModel.h
    src/app/CellModel.cpp
    src/app/SymbolRegistry.h
    src/app/SymbolRegistry.cpp
    src/app/SliderSettings.h
    src/app/SliderSettings.cpp
    src/app/PageModel.h
    src/app/PageModel.cpp
    src/app/OutlineModel.h
    src/app/OutlineModel.cpp
    src/app/NotebookDocument.h
    src/app/NotebookDocument.cpp
    src/app/NotebookSliders.cpp
    src/app/LuaCellFileStore.h
    src/app/LuaCellFileStore.cpp
    src/app/NotebookSerializer.h
    src/app/NotebookSerializer.cpp
    src/app/UndoCommands.h
    src/app/UndoCommands.cpp
    src/app/NotebookExporter.h
    src/app/NotebookExporter.cpp
    src/app/NotebookRecovery.h
    src/app/NotebookRecovery.cpp
    src/app/WorkspaceManager.h
    src/app/WorkspaceManager.cpp
    src/app/StartupLog.h
    src/app/StartupLog.cpp
    src/engine/MaximaSession.h
    src/engine/MaximaSession.cpp
    src/engine/LuaSession.h
    src/engine/LuaSession.cpp
    src/engine/LuaSyntaxChecker.h
    src/engine/LuaSyntaxChecker.cpp
    src/engine/LuaLinter.h
    src/engine/LuaLinter.cpp
    src/engine/LuaLanguageClient.h
    src/engine/LuaLanguageClient.cpp
    src/engine/MaximaReference.h
    src/engine/MaximaReference.cpp
    src/engine/GnuplotEngine.h
    src/engine/GnuplotEngine.cpp
    src/engine/PlotTrace.h
    src/engine/PlotTrace.cpp
    src/engine/LatexEngine.h
    src/engine/LatexEngine.cpp
    src/engine/ProcessReaper.h
    src/math/MathAst.h
    src/math/LatexParser.h
    src/math/LatexParser.cpp
    src/math/MathFormulaRenderer.h
    src/math/MathFormulaRenderer.cpp
    src/math/MathFormulaItem.h
    src/math/MathFormulaItem.cpp
    src/math/MaximaSymbolFormatter.h
    src/math/MaximaSymbolFormatter.cpp
    src/mcp/McpTools.h
    src/mcp/McpTools.cpp
    src/mcp/McpProtocol.h
    src/mcp/McpProtocol.cpp
    src/mcp/McpServer.h
    src/mcp/McpServer.cpp
    src/mcp/McpBridge.h
    src/mcp/McpBridge.cpp
)

set(SMAXPLUS_BUILD_VERSION "" CACHE STRING "Version label for packaged builds")
if(SMAXPLUS_BUILD_VERSION STREQUAL "")
    set(SMAXPLUS_BUILD_VERSION "${PROJECT_VERSION}")
elseif(NOT SMAXPLUS_BUILD_VERSION MATCHES "^[A-Za-z0-9][A-Za-z0-9._+-]*$")
    message(FATAL_ERROR
        "SMAXPLUS_BUILD_VERSION must start with a letter or digit and contain only "
        "letters, digits, dots, underscores, plus signs or hyphens.")
endif()

target_compile_definitions(smaxplus_core PUBLIC
    SMAXPLUS_VERSION="${SMAXPLUS_BUILD_VERSION}"
)

target_include_directories(smaxplus_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(smaxplus_core PUBLIC
    Qt6::Core
    Qt6::Concurrent
    Qt6::Gui
    Qt6::Network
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
    PRIVATE
    smaxplus_lua
)

qt_add_executable(smaxplus
    src/main.cpp
)

set(SMAX_QML_FILES
    src/qml/EditorFocus.js
    src/qml/IconToolButton.qml
    src/qml/CodeEditorBox.qml
    src/qml/CellCardFrame.qml
    src/qml/Main.qml
    src/qml/NotebookPage.qml
    src/qml/MathCellCard.qml
    src/qml/LuaCellCard.qml
    src/qml/PlotCellCard.qml
    src/qml/PlotToolbar.qml
    src/qml/PlotTraceOverlay.qml
    src/qml/PlotHelpers.js
    src/qml/PlotSvgCanvas.qml
    src/qml/SliderPanel.qml
    src/qml/MarkdownCellCard.qml
    src/qml/LatexCellCard.qml
    src/qml/ImageCellCard.qml
    src/qml/ImageFileDialogs.qml
    src/qml/CellDragHandle.qml
    src/qml/CellTitleEditor.qml
    src/qml/CellPageMoveButton.qml
    src/qml/NotebookConfigDialog.qml
    src/qml/DockPanel.qml
    src/qml/PaletteView.qml
    src/qml/OutlineView.qml
    src/qml/PagesView.qml
    src/qml/InspectorView.qml
    src/qml/SymbolsView.qml
    src/qml/ReferenceView.qml
    src/qml/GuidePage.qml
    src/qml/RecoveryDialog.qml
    src/qml/SettingsDialog.qml
    src/qml/ToolInstallMessage.qml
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

install(FILES dk.insanitysmp.smaxplus.xml
    DESTINATION ${CMAKE_INSTALL_DATADIR}/mime/packages
)

install(FILES icons/dk.insanitysmp.smaxplus.svg
    DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps
)

install(FILES LICENSE.txt THIRD_PARTY_LICENSES.md
    DESTINATION ${CMAKE_INSTALL_DOCDIR}
)

if(BUILD_TESTING)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    add_subdirectory(tests)
endif()
