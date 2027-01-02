# hxidm: the QML desktop app (owner W5). Talks to the core only through include/hxidm/services.h;
# AppRuntime (wiring.cpp, lib hxidm_wiring) is the single place the real core gets plugged in.
# Widgets is found at the root; Quick, QuickControls2 come global from HxUi.

qt_add_library(hxidm_appmodels STATIC
    TaskListModel.h TaskListModel.cpp
    TaskFilterModel.h TaskFilterModel.cpp
    TaskFormat.h TaskFormat.cpp
    DemoTaskManager.h DemoTaskManager.cpp DemoTaskSeed.cpp
    DemoServices.h DemoServices.cpp
    AppController.h AppController.cpp AppControllerActions.cpp
    PageDiscovery.h PageDiscovery.cpp
    BrowserModel.h BrowserModel.cpp
    ShareText.h ShareText.cpp
    AppSettings.h AppSettings.cpp
    PluginListModel.h PluginListModel.cpp
    UpstreamListModel.h UpstreamListModel.cpp
    RssBridge.h RssBridge.cpp
    SingleInstance.h SingleInstance.cpp
    TrayIcon.h TrayIcon.cpp
    TrayPresenter.h TrayPresenter.cpp
)
target_include_directories(hxidm_appmodels PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(hxidm_appmodels PUBLIC hxidm::contract hxidm_rss Qt6::Core Qt6::Gui Qt6::Network)

if(NOT TARGET hxidm_island)   # src/island is not in the root module list
    add_subdirectory(${CMAKE_SOURCE_DIR}/src/island ${CMAKE_BINARY_DIR}/src/island)
endif()

# AppRuntime: the real core, engines, plugin host, hooks, RSS and API behind the UI (also used by tests/e2e).
qt_add_library(hxidm_wiring STATIC wiring.h wiring.cpp wiringparts.h wiringparts.cpp wiringdemo.cpp)
target_link_libraries(hxidm_wiring PUBLIC hxidm_appmodels hxidm_core hxidm_http hxidm_bt hxidm_media
    hxidm_plugin hxidm_hooks hxidm_rss hxidm_api hxidm_island)
target_compile_definitions(hxidm_wiring PRIVATE HXIDM_PLUGIN_BUILD_DIR="${HXIDM_PLUGIN_OUTPUT_DIR}")
add_dependencies(hxidm_wiring hxidm_hello_hook hxidm_quark hxidm_uc hxidm_baidu hxidm_unpack hxidm_browser_session
    hxidm_js_plugins)

# NativeBridge: `hxidm --native-messaging` hands browser downloads to the running app (SingleInstance, then REST).
qt_add_library(hxidm_nativebridge STATIC NativeBridge.h NativeBridge.cpp)
target_link_libraries(hxidm_nativebridge PUBLIC hxidm_appmodels hxidm_api)

# FilePicker: every file / folder pick goes through the xdg portal (HX-Erabu), then hx-pick, then Qt's dialog.
find_package(Qt6 6.8 REQUIRED COMPONENTS DBus Qml)
qt_add_library(hxidm_filepicker STATIC PickRequest.h PortalFileChooser.h PortalFileChooser.cpp FilePicker.h FilePicker.cpp)
target_include_directories(hxidm_filepicker PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(hxidm_filepicker PUBLIC Qt6::Core Qt6::DBus Qt6::Qml Qt6::Widgets)

qt_add_executable(hxidm
    main.cpp
    ImEnv.h ImEnv.cpp
    TrayController.h TrayController.cpp
    UiHost.h UiHost.cpp
    Screenshooter.h Screenshooter.cpp
)

set(_qml_dir ${CMAKE_SOURCE_DIR}/qml)
file(GLOB _qml_files RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} CONFIGURE_DEPENDS ${_qml_dir}/*.qml ${_qml_dir}/*.js)
foreach(f ${_qml_files})
    get_filename_component(_alias ${f} NAME)
    set_source_files_properties(${f} PROPERTIES QT_RESOURCE_ALIAS ${_alias})
endforeach()

qt_add_qml_module(hxidm
    URI HxIdm
    VERSION 1.0
    QML_FILES ${_qml_files}
)
# The window icon: the hand-made PNGs per size from packaging/icons (small sizes are tighter crops).
set(_icon_files)
foreach(size 16 22 24 32 48 64 128 256 512)
    list(APPEND _icon_files ${CMAKE_SOURCE_DIR}/packaging/icons/hx-idm-${size}.png)
endforeach()
qt_add_resources(hxidm "hxidm_icons" PREFIX "/icons" BASE ${CMAKE_SOURCE_DIR}/packaging/icons FILES ${_icon_files})
target_link_libraries(hxidm PRIVATE hxidm_wiring hxidm_nativebridge hxidm_filepicker Qt6::Widgets Qt6::Quick Qt6::QuickControls2)
hxui_link(hxidm)

if(HXIDM_BUILD_TESTS)
    # the input method environment: Wayland text-input first, the requested module as fallback, never xcb
    qt_add_executable(tst_imenv tests/tst_imenv.cpp ImEnv.cpp)
    target_include_directories(tst_imenv PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(tst_imenv PRIVATE Qt6::Core Qt6::Test)
    add_test(NAME imenv COMMAND tst_imenv)

    qt_add_executable(tst_appmodels tests/tst_appmodels.cpp)
    target_link_libraries(tst_appmodels PRIVATE hxidm_appmodels Qt6::Test)
    target_compile_definitions(tst_appmodels PRIVATE HXIDM_SOURCE_DIR="${CMAKE_SOURCE_DIR}"   # plugins/ manifests
        HXIDM_PROJECT_VERSION="${PROJECT_VERSION}")
    add_test(NAME app_models COMMAND tst_appmodels)
    set_tests_properties(app_models PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    # 浏览器 page (#32): page discovery and BrowserModel on a local site and a synthetic Firefox profile
    qt_add_executable(tst_discovery tests/tst_discovery.cpp)
    target_link_libraries(tst_discovery PRIVATE hxidm_appmodels hxidm_core hxidm_browser_core Qt6::Test Qt6::Sql)
    add_test(NAME app_discovery COMMAND tst_discovery)
    set_tests_properties(app_discovery PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60)

    qt_add_executable(tst_upstreammodel tests/tst_upstreammodel.cpp)
    target_link_libraries(tst_upstreammodel PRIVATE hxidm_appmodels Qt6::Test)
    add_test(NAME app_upstream_model COMMAND tst_upstreammodel)

    qt_add_executable(tst_tray tests/tst_tray.cpp)
    target_link_libraries(tst_tray PRIVATE hxidm_appmodels Qt6::Test)
    target_compile_definitions(tst_tray PRIVATE HXIDM_ICON_DIR="${CMAKE_SOURCE_DIR}/packaging/icons")
    add_test(NAME app_tray COMMAND tst_tray)
    set_tests_properties(app_tray PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60)

    # PluginForm / PluginsPanel (qml/) on the real HxUi: the json editor, raw text out, list roles.
    find_package(Qt6 QUIET COMPONENTS QuickTest)
    if(TARGET Qt6::QuickTest)
        qt_add_executable(tst_pluginform tests/tst_pluginform.cpp)
        target_link_libraries(tst_pluginform PRIVATE Qt6::QuickTest Qt6::Quick)
        hxui_link(tst_pluginform)
        target_compile_definitions(tst_pluginform PRIVATE QUICK_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests")
        add_test(NAME app_plugin_form COMMAND tst_pluginform)
        set_tests_properties(app_plugin_form PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60)

        # the details pane keeps its delegates across progress updates (#28)
        qt_add_executable(tst_detailspane tests/details/tst_detailspane.cpp)
        target_link_libraries(tst_detailspane PRIVATE Qt6::QuickTest Qt6::Quick)
        hxui_link(tst_detailspane)
        target_compile_definitions(tst_detailspane PRIVATE QUICK_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/details")
        add_test(NAME app_details_pane COMMAND tst_detailspane)
        set_tests_properties(app_details_pane PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60)

        # qml/Fmt.js and qml/F3Segments.js: byte maps of a multi-file row, element reads per tick (#26)
        qt_add_executable(tst_qmlfmt tests/tst_qmlfmt.cpp)
        target_link_libraries(tst_qmlfmt PRIVATE Qt6::QuickTest Qt6::Quick)
        target_compile_definitions(tst_qmlfmt PRIVATE QUICK_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/qmlfmt")
        add_test(NAME app_qml_fmt COMMAND tst_qmlfmt)
        set_tests_properties(app_qml_fmt PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60)
    endif()

    qt_add_executable(tst_singleinstance tests/tst_singleinstance.cpp)
    target_link_libraries(tst_singleinstance PRIVATE hxidm_appmodels Qt6::Test)
    add_test(NAME app_single_instance COMMAND tst_singleinstance)
    set_tests_properties(app_single_instance PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 30)

    # The native messaging host end to end: framed stdin/stdout -> NativeBridge -> a real SingleInstance socket.
    qt_add_executable(tst_nativebridge tests/tst_nativebridge.cpp)
    target_link_libraries(tst_nativebridge PRIVATE hxidm_nativebridge Qt6::Test)
    add_test(NAME app_native_bridge COMMAND tst_nativebridge)
    set_tests_properties(app_native_bridge PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 30)

    # FilePicker against a fake org.freedesktop.portal.Desktop on a private session bus.
    find_program(DBUS_RUN_SESSION dbus-run-session REQUIRED)
    qt_add_executable(tst_filepicker tests/tst_filepicker.cpp)
    target_link_libraries(tst_filepicker PRIVATE hxidm_filepicker Qt6::Test)
    add_test(NAME app_file_picker COMMAND ${DBUS_RUN_SESSION} -- $<TARGET_FILE:tst_filepicker>)
    set_tests_properties(app_file_picker PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60)

    # `hxidm --version` is project(VERSION) + the git build id, the plain project(VERSION) with -DHXIDM_RELEASE=ON
    # (what CI's AppImage smoke test greps for)
    string(REPLACE "+" "\\+" _version_re "${HXIDM_VERSION_FULL}")
    add_test(NAME app_version COMMAND hxidm --version)
    set_tests_properties(app_version PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 30
                         PASS_REGULAR_EXPRESSION " ${_version_re}\n$")

    # The whole UI built and torn down 4 times on the real core (scratch dirs): no window left, no RSS growth.
    add_test(NAME app_ui_recreate COMMAND hxidm --recreate-check 4)
    set_tests_properties(app_ui_recreate PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software" TIMEOUT 90)
endif()
