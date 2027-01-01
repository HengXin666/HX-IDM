find_package(LibtorrentRasterbar 2.0 REQUIRED)

qt_add_library(hxidm_bt STATIC
    bt.h
    BtEngine.cpp
    BtJob.h BtJob.cpp BtJobFiles.cpp
    BtOptions.h BtOptions.cpp
    BtSession.h BtSession.cpp
    TorrentSource.h TorrentSource.cpp
    PieceMap.h PieceMap.cpp
)
target_include_directories(hxidm_bt PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(hxidm_bt PUBLIC hxidm::contract Qt6::Network LibtorrentRasterbar::torrent-rasterbar)
