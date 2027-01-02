qt_add_executable(tst_pluginhost tst_pluginhost.cpp testhttpserver.h testregistry.h testdata.h testqfile.h)
target_link_libraries(tst_pluginhost PRIVATE hxidm_plugin Qt6::Test Qt6::Network)
target_compile_definitions(tst_pluginhost PRIVATE
    HXIDM_SOURCE_PLUGINS="${PROJECT_SOURCE_DIR}/plugins"
    HXIDM_BUILT_PLUGINS="${HXIDM_PLUGIN_OUTPUT_DIR}")
add_dependencies(tst_pluginhost hxidm_hello_hook hxidm_js_plugins)
add_test(NAME plugin.host COMMAND tst_pluginhost)
set_tests_properties(plugin.host PROPERTIES TIMEOUT 60 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

qt_add_executable(tst_quark tst_quark.cpp fakequark.h testregistry.h)
target_link_libraries(tst_quark PRIVATE hxidm_quark_core hxidm_core hxidm_http hxidm_plugin Qt6::Test Qt6::Network Qt6::Sql)
target_compile_definitions(tst_quark PRIVATE HXIDM_BUILT_PLUGINS="${HXIDM_PLUGIN_OUTPUT_DIR}")
add_dependencies(tst_quark hxidm_quark)
add_test(NAME plugin.quark COMMAND tst_quark)
set_tests_properties(plugin.quark PROPERTIES TIMEOUT 120 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

qt_add_executable(tst_upstreams tst_upstreams.cpp testhttpserver.h testregistry.h testdata.h testupstreams.h)
target_link_libraries(tst_upstreams PRIVATE hxidm_plugin Qt6::Test Qt6::Network)
target_compile_definitions(tst_upstreams PRIVATE HXIDM_SOURCE_PLUGINS="${PROJECT_SOURCE_DIR}/plugins")
add_test(NAME plugin.upstreams COMMAND tst_upstreams)
set_tests_properties(plugin.upstreams PROPERTIES TIMEOUT 60 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

qt_add_executable(tst_mikuclub tst_mikuclub.cpp testhttpserver.h testregistry.h testdata.h testmikuclub.h)
target_link_libraries(tst_mikuclub PRIVATE hxidm_plugin Qt6::Test Qt6::Network)
target_compile_definitions(tst_mikuclub PRIVATE HXIDM_SOURCE_PLUGINS="${PROJECT_SOURCE_DIR}/plugins")
add_test(NAME plugin.mikuclub COMMAND tst_mikuclub)
set_tests_properties(plugin.mikuclub PROPERTIES TIMEOUT 60 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
