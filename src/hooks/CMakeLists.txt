qt_add_library(hxidm_hooks STATIC hooks.h WebhookHook.cpp PostProcessHook.cpp)
target_include_directories(hxidm_hooks PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(hxidm_hooks PUBLIC hxidm::contract Qt6::Network)
