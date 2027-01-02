# plugins/browser-session (#32): Firefox tabs + cookies on synthetic profiles, and the module through PluginHost.
qt_add_executable(tst_browsersession tst_browsersession.cpp profilefixture.h ../plugin/testregistry.h)
target_link_libraries(tst_browsersession PRIVATE hxidm_browser_core hxidm_plugin Qt6::Test Qt6::Sql)
target_compile_definitions(tst_browsersession PRIVATE HXIDM_BUILT_PLUGINS="${HXIDM_PLUGIN_OUTPUT_DIR}")
add_dependencies(tst_browsersession hxidm_browser_session)
add_test(NAME browser.session COMMAND tst_browsersession)
set_tests_properties(browser.session PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60)
