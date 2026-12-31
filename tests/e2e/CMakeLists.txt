# End-to-end tests over the real core, engines and the app's wiring (AppRuntime); needs the app build.
if(NOT TARGET hxidm_wiring)
    return()
endif()
qt_add_executable(tst_e2e tst_e2e.cpp
    ../http/RangeServer.h ../http/RangeServer.cpp
    ../bt/Swarm.h ../bt/Swarm.cpp
    ../plugin/testhttpserver.h)
target_link_libraries(tst_e2e PRIVATE hxidm_wiring Qt6::Test Qt6::Network)
target_compile_definitions(tst_e2e PRIVATE HXIDM_BUILT_PLUGINS="${HXIDM_PLUGIN_OUTPUT_DIR}")
add_test(NAME e2e COMMAND tst_e2e)
set_tests_properties(e2e PROPERTIES TIMEOUT 120 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
