qt_add_executable(tst_http_units tst_http_units.cpp)
target_link_libraries(tst_http_units PRIVATE hxidm_http Qt6::Test)
add_test(NAME http_units COMMAND tst_http_units)

qt_add_executable(tst_http_engine tst_http_engine.cpp RangeServer.h RangeServer.cpp)
target_link_libraries(tst_http_engine PRIVATE hxidm_http Qt6::Test Qt6::Network)
add_test(NAME http_engine COMMAND tst_http_engine)
set_tests_properties(http_engine PROPERTIES TIMEOUT 120)
