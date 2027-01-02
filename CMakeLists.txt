cmake_minimum_required(VERSION 3.24)
project(HX-IDM VERSION 0.2.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Quick Qml Network Sql Concurrent Test HttpServer WebSockets)
# Found here, not only in the module dirs, so Qt's executable finalizer sees every imported target
# (otherwise: "target mentioned as a dependency ... but not declared").
option(HXIDM_BUILD_APP "Build the QML app (needs HX-UI-Qt)" ON)
if(HXIDM_BUILD_APP)
    find_package(Qt6 6.8 REQUIRED COMPONENTS Widgets)
endif()
qt_standard_project_setup(REQUIRES 6.8)

option(HXIDM_BUILD_TESTS "Build tests" ON)

# The version: project(VERSION) above is the only place it is written (CI and packaging/build-appimage.sh read it
# from there too); the build id comes from git. Everything includes <hxidm/version.h> through hxidm::contract.
include(cmake/HxidmVersion.cmake)

# Contract headers: the only thing modules share.
add_library(hxidm_contract INTERFACE)
add_library(hxidm::contract ALIAS hxidm_contract)
target_include_directories(hxidm_contract INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(hxidm_contract INTERFACE Qt6::Core Qt6::Concurrent hxidm::version)
# Q_OBJECT classes in contract headers need moc once.
add_library(hxidm_contract_moc STATIC include/hxidm/engine.h include/hxidm/services.h)
target_link_libraries(hxidm_contract_moc PUBLIC hxidm_contract)
target_link_libraries(hxidm_contract INTERFACE hxidm_contract_moc)

if(HXIDM_BUILD_TESTS)
    enable_testing()
endif()

# Each module owns its directory and CMakeLists.txt (docs/ARCHITECTURE.md §9).
foreach(dir src/core src/engines/http src/engines/bt src/engines/media src/plugin src/rss src/hooks src/api plugins cli)
    if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/${dir}/CMakeLists.txt)
        add_subdirectory(${dir})
    endif()
endforeach()

if(HXIDM_BUILD_APP AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/app/CMakeLists.txt)
    include(FetchContent)
    FetchContent_Declare(HxUiQt
        GIT_REPOSITORY https://github.com/HengXin666/HX-UI-Qt.git
        # The modern UI (HX-UI-Qt 0.25.0, feat/modern-ui #60) with the download components (SegmentMap, SpeedGraph,
        # TransferRow, FileTreeSelector, DropZone) and Sidebar.appIconRound on top (HengXin666/HX-UI-Qt#66).
        # TODO(pin): bump to the release tag before merge.
        GIT_TAG        2434cba8d4db4f12cef3b706860e1c2b551f8f80
        GIT_SHALLOW    FALSE)
    FetchContent_MakeAvailable(HxUiQt)
    add_subdirectory(src/app)
endif()

if(HXIDM_BUILD_TESTS AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/tests/CMakeLists.txt)
    add_subdirectory(tests)
endif()
