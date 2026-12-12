function(smax_add_test target source)
    add_executable(${target} ${source})
    target_link_libraries(${target} PRIVATE smaxplus_core Qt6::Test)
    add_test(NAME ${target} COMMAND ${target})
endfunction()

smax_add_test(tst_latexparser tst_latexparser.cpp)
smax_add_test(tst_maximasymbolformatter tst_maximasymbolformatter.cpp)
smax_add_test(tst_latexengine tst_latexengine.cpp)
smax_add_test(tst_gnuplotengine tst_gnuplotengine.cpp)
smax_add_test(tst_notebookio tst_notebookio.cpp)
smax_add_test(tst_maximasession tst_maximasession.cpp)
smax_add_test(tst_maximareference tst_maximareference.cpp)
smax_add_test(tst_undo tst_undo.cpp)
smax_add_test(tst_mcpprotocol tst_mcpprotocol.cpp)
smax_add_test(tst_mcptools tst_mcptools.cpp)
smax_add_test(tst_mcpbridge tst_mcpbridge.cpp)

smax_add_test(tst_plottoolbar tst_plottoolbar.cpp)
# Use the same resource URLs as the generated qmldir, even when the build
# directory is on the QML import path and Qt prefers qrc over local files.
set(toolbar_qml_prefix "/qt/qml/dk/insanitysmp/smaxplus")
list(TRANSFORM SMAX_QML_FILES PREPEND "${PROJECT_SOURCE_DIR}/" OUTPUT_VARIABLE toolbar_qml_files)
qt_add_resources(tst_plottoolbar "toolbar_qml"
    PREFIX "${toolbar_qml_prefix}"
    BASE "${PROJECT_SOURCE_DIR}/src/qml"
    FILES ${toolbar_qml_files}
)
target_compile_definitions(tst_plottoolbar PRIVATE SMAXPLUS_QML_URL="qrc:${toolbar_qml_prefix}")
if(WIN32)
    set_tests_properties(tst_plottoolbar PROPERTIES ENVIRONMENT "QT_FORCE_STDERR_LOGGING=1")
endif()

# Opt-in Linux measurements use getrusage and /proc. No time limits in CI.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_executable(bench_performance EXCLUDE_FROM_ALL bench_performance.cpp)
    target_link_libraries(bench_performance PRIVATE smaxplus_core)
endif()
