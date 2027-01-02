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

# 下载完自动解压 (plugins/unpack): archive sniffing + the extract runner live in a static lib the tests and the quark
# plugin link; the module wraps the hook.
qt_add_library(hxidm_unpack_core STATIC
    unpack/archivesniff.h unpack/archivesniff.cpp
    unpack/unpacker.h unpack/unpacker.cpp
    unpack/unpackhook.h unpack/unpackhook.cpp)
target_include_directories(hxidm_unpack_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/unpack)
target_link_libraries(hxidm_unpack_core PUBLIC hxidm::contract Qt6::Core)
set_target_properties(hxidm_unpack_core PROPERTIES POSITION_INDEPENDENT_CODE ON)

qt_add_plugin(hxidm_unpack CLASS_NAME UnpackPlugin unpack/unpackplugin.h unpack/unpackplugin.cpp)
target_link_libraries(hxidm_unpack PRIVATE hxidm_unpack_core)
set_target_properties(hxidm_unpack PROPERTIES LIBRARY_OUTPUT_DIRECTORY ${HXIDM_PLUGIN_OUTPUT_DIR})
target_sources(hxidm_unpack PRIVATE unpack/unpack.json)

# Quark-family share engine (plugins/quark): the flow lives in a static lib the tests link directly; two modules wrap
# it, hx.quark (夸克网盘) and hx.uc (UC网盘), one provider profile each.
qt_add_library(hxidm_quark_core STATIC
    quark/quarkcommon.h quark/quarkcommon.cpp
    quark/credentials.h quark/credentials.cpp
    quark/quarkapi.h quark/quarkapi.cpp
    quark/ledger.h quark/ledger.cpp
    quark/quarkjob.h quark/quarkjob.cpp
    quark/unpack.h quark/unpack.cpp
    quark/quarkengine.h quark/quarkengine.cpp
    quark/familyplugin.h quark/familyplugin.cpp)
target_include_directories(hxidm_quark_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/quark)
# Contract headers and their moc only; never the host's module libs.
target_link_libraries(hxidm_quark_core PUBLIC hxidm::contract hxidm_unpack_core Qt6::Network Qt6::Sql)
target_compile_definitions(hxidm_quark_core PRIVATE HXIDM_QUARK_BUNDLED_DIR="${HXIDM_PLUGIN_OUTPUT_DIR}/quark")
set_target_properties(hxidm_quark_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
# The module carries its own copy of the contract moc (Job signals), so that lib must be PIC too.
set_target_properties(hxidm_contract_moc PROPERTIES POSITION_INDEPENDENT_CODE ON)

qt_add_plugin(hxidm_quark CLASS_NAME QuarkPlugin quark/quarkplugin.h)
target_link_libraries(hxidm_quark PRIVATE hxidm_quark_core)
set_target_properties(hxidm_quark PROPERTIES LIBRARY_OUTPUT_DIRECTORY ${HXIDM_PLUGIN_OUTPUT_DIR})
target_sources(hxidm_quark PRIVATE quark/quark.json)
add_custom_command(OUTPUT ${HXIDM_PLUGIN_OUTPUT_DIR}/quark/quark-unpack.py
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_CURRENT_SOURCE_DIR}/quark/quark-unpack.py ${HXIDM_PLUGIN_OUTPUT_DIR}/quark/quark-unpack.py
    DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/quark/quark-unpack.py)
add_custom_target(hxidm_quark_unpack ALL DEPENDS ${HXIDM_PLUGIN_OUTPUT_DIR}/quark/quark-unpack.py)
add_dependencies(hxidm_quark hxidm_quark_unpack)

qt_add_plugin(hxidm_uc CLASS_NAME UcPlugin quark/ucplugin.h)
target_link_libraries(hxidm_uc PRIVATE hxidm_quark_core)
set_target_properties(hxidm_uc PROPERTIES LIBRARY_OUTPUT_DIRECTORY ${HXIDM_PLUGIN_OUTPUT_DIR})
target_sources(hxidm_uc PRIVATE quark/uc.json)
add_dependencies(hxidm_uc hxidm_quark_unpack)

set(HXIDM_JS_PLUGINS generic-media-sniffer lanzou mikuclub mirror-list netdisk-template qq-flash-transfer tianyi)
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

# Browser session (plugins/browser-session): Firefox tabs + cookies as a CookieSource. The reader is a static lib the
# tests and `hxidm-cli browser-tabs` link directly; the module wraps it.
find_package(PkgConfig REQUIRED)
pkg_check_modules(LZ4 REQUIRED IMPORTED_TARGET liblz4)
qt_add_library(hxidm_browser_core STATIC
    browser-session/cookiejar.h browser-session/cookiejar.cpp
    browser-session/firefox.h browser-session/firefox.cpp
    browser-session/firefoxsession.h browser-session/firefoxsession.cpp)
target_include_directories(hxidm_browser_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/browser-session)
target_link_libraries(hxidm_browser_core PUBLIC hxidm::contract Qt6::Sql PRIVATE PkgConfig::LZ4)
set_target_properties(hxidm_browser_core PROPERTIES POSITION_INDEPENDENT_CODE ON)

qt_add_plugin(hxidm_browser_session CLASS_NAME BrowserSessionPlugin
    browser-session/browsersessionplugin.h browser-session/browsersessionplugin.cpp)
target_link_libraries(hxidm_browser_session PRIVATE hxidm_browser_core)
set_target_properties(hxidm_browser_session PROPERTIES LIBRARY_OUTPUT_DIRECTORY ${HXIDM_PLUGIN_OUTPUT_DIR})
target_sources(hxidm_browser_session PRIVATE browser-session/browser-session.json)

# 百度网盘 share engine (plugins/baidu): its own protocol; reuses the Quark family's ledger and Firefox cookie reader.
qt_add_library(hxidm_baidu_core STATIC
    baidu/baiducommon.h baidu/baiducommon.cpp
    baidu/baiduapi.h baidu/baiduapi.cpp
    baidu/baidujob.h baidu/baidujob.cpp
    baidu/baiduengine.h baidu/baiduengine.cpp)
target_include_directories(hxidm_baidu_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/baidu)
target_link_libraries(hxidm_baidu_core PUBLIC hxidm_quark_core)
set_target_properties(hxidm_baidu_core PROPERTIES POSITION_INDEPENDENT_CODE ON)

qt_add_plugin(hxidm_baidu CLASS_NAME BaiduPlugin baidu/baiduplugin.h)
target_link_libraries(hxidm_baidu PRIVATE hxidm_baidu_core)
set_target_properties(hxidm_baidu PROPERTIES LIBRARY_OUTPUT_DIRECTORY ${HXIDM_PLUGIN_OUTPUT_DIR})
target_sources(hxidm_baidu PRIVATE baidu/baidu.json)
