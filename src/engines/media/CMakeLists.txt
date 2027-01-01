find_package(OpenSSL REQUIRED COMPONENTS Crypto)
qt_add_library(hxidm_media STATIC
    media.h MediaPlan.h
    Aes128.h Aes128.cpp
    HlsPlaylist.h HlsPlaylist.cpp
    DashMpd.h DashMpd.cpp
    FragmentFetcher.h FragmentFetcher.cpp
    MediaJob.h MediaJob.cpp
    HlsEngine.cpp DashEngine.cpp)
target_include_directories(hxidm_media PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(hxidm_media PUBLIC hxidm::contract Qt6::Network PRIVATE OpenSSL::Crypto Qt6::Concurrent)
