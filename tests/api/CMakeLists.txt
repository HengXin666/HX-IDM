find_package(Qt6 6.8 REQUIRED COMPONENTS Test WebSockets Network)

qt_add_executable(tst_api tst_api.cpp faketaskmanager.h)
target_link_libraries(tst_api PRIVATE hxidm_api Qt6::Test Qt6::WebSockets Qt6::Network)
target_compile_definitions(tst_api PRIVATE HXIDM_CLI_PATH="$<TARGET_FILE:hxidm-cli>")
add_dependencies(tst_api hxidm-cli)
add_test(NAME api COMMAND tst_api)
set_tests_properties(api PROPERTIES TIMEOUT 60 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
