qt_add_library(hxidm_plugin STATIC
    pluginhost.h pluginhost.cpp
    pluginsettings.h pluginsettings.cpp
    proxies.h proxies.cpp
    calltable.h calltable.cpp
    jsmanifest.h jsmanifest.cpp
    jsconvert.h jsconvert.cpp
    jsbridge.h jsbridge.cpp
    jsruntime.h jsruntime.cpp
    jsplugin.h jsplugin.cpp
    upstreamjson.h upstreamjson.cpp
    upstreamprober.h upstreamprober.cpp
    upstreammonitor.h upstreammonitor.cpp
)
target_include_directories(hxidm_plugin PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(hxidm_plugin PUBLIC hxidm::contract Qt6::Qml Qt6::Network)
