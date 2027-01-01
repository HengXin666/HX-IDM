# hxidm_island: HX-IDM's cards on HX-Island over the session bus (docs/island.md). Linux only; elsewhere the
# provider builds without D-Bus and registerOnBus() returns false.
qt_add_library(hxidm_island STATIC island.h island.cpp cards.h cards.cpp)
target_include_directories(hxidm_island PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(hxidm_island PUBLIC hxidm::contract Qt6::Gui PRIVATE hxidm_core)   # presetWanted
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(Qt6 6.8 REQUIRED COMPONENTS DBus GLOBAL)
    target_sources(hxidm_island PRIVATE dbusadaptor.h dbusadaptor.cpp)
    target_link_libraries(hxidm_island PUBLIC Qt6::DBus)
    target_compile_definitions(hxidm_island PRIVATE HXIDM_ISLAND_DBUS)
endif()
