qt_add_executable(tst_bt tst_bt.cpp Swarm.h Swarm.cpp RangeServer.h RangeServer.cpp)
target_link_libraries(tst_bt PRIVATE hxidm_bt Qt6::Test Qt6::Network)
add_test(NAME bt COMMAND tst_bt)
set_tests_properties(bt PROPERTIES TIMEOUT 120)
