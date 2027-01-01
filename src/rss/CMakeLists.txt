qt_add_library(hxidm_rss STATIC rss.h RssParser.cpp RssJson.h RssJson.cpp RssService.cpp)
target_include_directories(hxidm_rss PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(hxidm_rss PUBLIC hxidm::contract Qt6::Network)
