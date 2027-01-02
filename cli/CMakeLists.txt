qt_add_executable(hxidm-cli main.cpp commands.h commands.cpp browsertabs.h browsertabs.cpp)
# browser-tabs reads the local Firefox profile with the browser-session plugin's reader (no app needed)
target_link_libraries(hxidm-cli PRIVATE hxidm_api hxidm_browser_core Qt6::Core Qt6::Network)
