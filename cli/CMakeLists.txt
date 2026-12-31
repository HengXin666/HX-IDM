qt_add_executable(hxidm-cli main.cpp commands.h commands.cpp)
target_link_libraries(hxidm-cli PRIVATE hxidm_api Qt6::Core Qt6::Network)
