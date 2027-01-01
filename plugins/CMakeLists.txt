# Example plugins. C++ plugins build as MODULE libraries; script plugins are copied as folders.
# Everything lands in HXIDM_PLUGIN_OUTPUT_DIR, which the app adds to its search dirs (<appDir>/plugins).
if(CMAKE_RUNTIME_OUTPUT_DIRECTORY)
    set(_hxidm_plugin_default ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/plugins)
else()
    set(_hxidm_plugin_default ${CMAKE_BINARY_DIR}/plugins-dist)
endif()
set(HXIDM_PLUGIN_OUTPUT_DIR ${_hxidm_plugin_default} CACHE PATH "Where example plugins are built/copied")

qt_add_plugin(hxidm_hello_hook CLASS_NAME HelloHookPlugin
    hello-hook/hellohook.h hello-hook/hellohook.cpp)
# Headers only: a plugin must not link the host's static libs (they would be duplicated in the .so).
target_include_directories(hxidm_hello_hook PRIVATE $<TARGET_PROPERTY:hxidm_contract,INTERFACE_INCLUDE_DIRECTORIES>)
target_link_libraries(hxidm_hello_hook PRIVATE Qt6::Core)
set_target_properties(hxidm_hello_hook PROPERTIES LIBRARY_OUTPUT_DIRECTORY ${HXIDM_PLUGIN_OUTPUT_DIR})
target_sources(hxidm_hello_hook PRIVATE hello-hook/hellohook.json)

set(HXIDM_JS_PLUGINS generic-media-sniffer mirror-list netdisk-template qq-flash-transfer)
set(_copied)
foreach(p ${HXIDM_JS_PLUGINS})
    foreach(f manifest.json main.js)
        add_custom_command(OUTPUT ${HXIDM_PLUGIN_OUTPUT_DIR}/${p}/${f}
            COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_CURRENT_SOURCE_DIR}/${p}/${f} ${HXIDM_PLUGIN_OUTPUT_DIR}/${p}/${f}
            DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/${p}/${f})
        list(APPEND _copied ${HXIDM_PLUGIN_OUTPUT_DIR}/${p}/${f})
    endforeach()
endforeach()
add_custom_target(hxidm_js_plugins ALL DEPENDS ${_copied})
