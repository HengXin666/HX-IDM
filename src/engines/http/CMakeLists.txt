find_package(CURL REQUIRED)

qt_add_library(hxidm_http STATIC
    http.h HttpEngine.cpp
    HttpJob.h HttpJob.cpp
    Downloader.h Downloader.cpp Transfers.cpp
    Probe.h Probe.cpp
    Curl.h Curl.cpp
    SegmentTable.h SegmentTable.cpp
    ResumeState.h ResumeState.cpp
    HttpParse.h HttpParse.cpp)
target_include_directories(hxidm_http PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(hxidm_http PUBLIC hxidm::contract PRIVATE CURL::libcurl)
