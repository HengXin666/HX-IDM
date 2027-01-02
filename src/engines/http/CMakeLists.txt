find_package(CURL REQUIRED)
find_package(OpenSSL REQUIRED COMPONENTS SSL)   # curlxx hands libcurl's OpenSSL one shared CA store (#30)

qt_add_library(hxidm_http STATIC
    http.h HttpEngine.cpp
    HttpJob.h HttpJob.cpp
    Downloader.h Downloader.cpp Transfers.cpp
    Probe.h Probe.cpp
    Curl.h Curl.cpp
    curlxx/curlxx.h curlxx/curlxx.cpp
    SegmentTable.h SegmentTable.cpp
    ResumeState.h ResumeState.cpp
    HttpParse.h HttpParse.cpp)
target_include_directories(hxidm_http PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(hxidm_http PUBLIC hxidm::contract PRIVATE CURL::libcurl OpenSSL::SSL)

# curlxx::Result is std::expected under C++23. Every translation unit that includes curlxx.h must agree on that,
# so the standard is set here and on the tests that include it (HXIDM_CURLXX_CXX_STANDARD), not made PUBLIC:
# only http.h is this module's interface.
if("cxx_std_23" IN_LIST CMAKE_CXX_COMPILE_FEATURES)
    set(HXIDM_CURLXX_CXX_STANDARD 23 CACHE INTERNAL "")
else()
    set(HXIDM_CURLXX_CXX_STANDARD 20 CACHE INTERNAL "")
endif()
set_target_properties(hxidm_http PROPERTIES CXX_STANDARD ${HXIDM_CURLXX_CXX_STANDARD})
