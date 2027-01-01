function(smax_add_test target source)
    add_executable(${target} ${source})
    target_link_libraries(${target} PRIVATE smaxplus_core Qt6::Test)
    add_test(NAME ${target} COMMAND ${target})
endfunction()

# Attach the QML module resources to a test executable so QML suites can load
# production QML files through SMAXPLUS_QML_URL without depending on the build
# tree being on QML_IMPORT_PATH. Resources are compiled into each test target
# (rather than a shared static library) to avoid linker dead-stripping of the
# QRC object file on MinGW/Windows.
function(smax_attach_qml_resources target)
    set(qml_prefix "/qt/qml/dk/insanitysmp/smaxplus")
    list(TRANSFORM SMAX_QML_FILES PREPEND "${PROJECT_SOURCE_DIR}/" OUTPUT_VARIABLE qml_files)
    qt_add_resources(${target} "qml_resources_${target}"
        PREFIX "${qml_prefix}"
        BASE "${PROJECT_SOURCE_DIR}/src/qml"
        FILES ${qml_files}
    )
    target_compile_definitions(${target} PRIVATE SMAXPLUS_QML_URL="qrc:${qml_prefix}")
    if(WIN32)
        set_tests_properties(${target} PROPERTIES ENVIRONMENT "QT_FORCE_STDERR_LOGGING=1")
    endif()
endfunction()

smax_add_test(tst_latexparser tst_latexparser.cpp)
smax_add_test(tst_notebookexporter tst_notebookexporter.cpp)
smax_add_test(tst_maximasymbolformatter tst_maximasymbolformatter.cpp)
smax_add_test(tst_latexengine tst_latexengine.cpp)
smax_add_test(tst_gnuplotengine tst_gnuplotengine.cpp)
smax_add_test(tst_notebookio tst_notebookio.cpp)
smax_add_test(tst_recovery tst_recovery.cpp)
smax_add_test(tst_maximasession tst_maximasession.cpp)
smax_add_test(tst_maximareference tst_maximareference.cpp)
smax_add_test(tst_undo tst_undo.cpp)
smax_add_test(tst_mcpprotocol tst_mcpprotocol.cpp)
smax_add_test(tst_mcptools tst_mcptools.cpp)
smax_add_test(tst_mcpbridge tst_mcpbridge.cpp)
smax_add_test(tst_startuplog tst_startuplog.cpp)

smax_add_test(tst_cellmodel tst_cellmodel.cpp)
smax_add_test(tst_symbolregistry tst_symbolregistry.cpp)
smax_add_test(tst_luasession tst_luasession.cpp)
smax_add_test(tst_luasyntaxchecker tst_luasyntaxchecker.cpp)
smax_add_test(tst_luacelllint tst_luacelllint.cpp)
smax_add_test(tst_lualanguageclient tst_lualanguageclient.cpp)
smax_add_test(tst_appsettings tst_appsettings.cpp)
smax_add_test(tst_luacellfiles tst_luacellfiles.cpp)
smax_add_test(tst_toolinstaller tst_toolinstaller.cpp)
smax_add_test(tst_toolpackageinstaller tst_toolpackageinstaller.cpp)
smax_add_test(tst_notebookdocument tst_notebookdocument.cpp)
smax_add_test(tst_interactivemath tst_interactivemath.cpp)
smax_add_test(tst_pages tst_pages.cpp)

smax_add_test(tst_plottoolbar tst_plottoolbar.cpp)
smax_attach_qml_resources(tst_plottoolbar)

smax_add_test(tst_qml_cells tst_qml_cells.cpp)
smax_attach_qml_resources(tst_qml_cells)

smax_add_test(tst_qml_dockviews tst_qml_dockviews.cpp)
smax_attach_qml_resources(tst_qml_dockviews)

smax_add_test(tst_qml_app tst_qml_app.cpp)
smax_attach_qml_resources(tst_qml_app)

# Opt-in Linux measurements use getrusage and /proc. No time limits in CI.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_executable(bench_performance EXCLUDE_FROM_ALL bench_performance.cpp)
    target_link_libraries(bench_performance PRIVATE smaxplus_core)
endif()
