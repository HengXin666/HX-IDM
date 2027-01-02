function(hxidm_core_test name)
    qt_add_executable(${name} ${name}.cpp)
    target_link_libraries(${name} PRIVATE hxidm_core Qt6::Test)
    add_test(NAME core.${name} COMMAND ${name})
    set_tests_properties(core.${name} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60)
endfunction()

foreach(t tst_statemachine tst_store tst_schedule tst_bandwidth tst_parser tst_grouping tst_export tst_taskmanager tst_resolveditems tst_multitask tst_shutdown tst_handoff)
    hxidm_core_test(${t})
endforeach()

if(TARGET hxidm_http)
    qt_add_executable(tst_multihttp tst_multihttp.cpp ../http/RangeServer.h ../http/RangeServer.cpp)
    target_link_libraries(tst_multihttp PRIVATE hxidm_core hxidm_http Qt6::Test Qt6::Network)
    add_test(NAME core.tst_multihttp COMMAND tst_multihttp)
    set_tests_properties(core.tst_multihttp PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60)

    qt_add_executable(tst_relink tst_relink.cpp ../http/RangeServer.h ../http/RangeServer.cpp)
    target_link_libraries(tst_relink PRIVATE hxidm_core hxidm_http Qt6::Test Qt6::Network)
    add_test(NAME core.tst_relink COMMAND tst_relink)
    set_tests_properties(core.tst_relink PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90)

    # over HTTPS (#30): the test CA is made when tests/http is configured, which happens before the build
    qt_add_executable(tst_multitls tst_multitls.cpp ../http/H2Server.h ../http/H2Server.cpp)
    target_link_libraries(tst_multitls PRIVATE hxidm_core hxidm_http Qt6::Test Qt6::Network Qt6::HttpServer)
    target_compile_definitions(tst_multitls PRIVATE HXIDM_TEST_TLS_DIR="${CMAKE_BINARY_DIR}/tests/http/tls")
    add_test(NAME core.tst_multitls COMMAND tst_multitls)
    set_tests_properties(core.tst_multitls PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 120)

    # CPU per GiB of the core without UI at ~30 MiB/s over 48 connections (#26); RUN_SERIAL: a CPU figure
    qt_add_executable(tst_cpu_budget tst_cpu_budget.cpp ../http/RangeServer.h ../http/RangeServer.cpp)
    target_link_libraries(tst_cpu_budget PRIVATE hxidm_core hxidm_http Qt6::Test Qt6::Network)
    add_test(NAME core.tst_cpu_budget COMMAND tst_cpu_budget)
    set_tests_properties(core.tst_cpu_budget PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 120 RUN_SERIAL TRUE)
endif()

# #32: CookieSource in the pipeline, with the browser-session plugin's reader on a synthetic profile
if(TARGET hxidm_http AND TARGET hxidm_browser_core)
    qt_add_executable(tst_cookiesource tst_cookiesource.cpp ../browser/profilefixture.h ../plugin/testhttpserver.h)
    target_link_libraries(tst_cookiesource PRIVATE hxidm_core hxidm_http hxidm_browser_core Qt6::Test Qt6::Network Qt6::Sql)
    add_test(NAME core.tst_cookiesource COMMAND tst_cookiesource)
    set_tests_properties(core.tst_cookiesource PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60)
endif()
