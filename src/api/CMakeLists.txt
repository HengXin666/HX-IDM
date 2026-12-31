find_package(Qt6 6.8 REQUIRED COMPONENTS HttpServer WebSockets Network)

qt_add_library(hxidm_api STATIC
    apiserver.h apiserver.cpp
    httpfrontend.h httpfrontend.cpp
    httpreply.h
    auth.h auth.cpp
    service.h service.cpp
    taskjson.h taskjson.cpp
    restapi.h restapi.cpp
    aria2rpc.h aria2rpc.cpp aria2status.cpp
    mcpserver.h mcpserver.cpp mcptools.cpp
    apiclient.h apiclient.cpp
    nativehost.h nativehost.cpp)
target_include_directories(hxidm_api PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(hxidm_api PUBLIC hxidm::contract Qt6::Network Qt6::HttpServer Qt6::WebSockets)
qt_add_resources(hxidm_api hxidm_api_resources
    PREFIX /hxidm/api
    BASE resources
    FILES resources/openapi.json)
