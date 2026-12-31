# hxidm: the QML desktop app (owner W5). Talks to the core only through include/hxidm/services.h;
# makeAppTaskManager() in wiring.cpp is the single place the real core gets plugged in.
find_package(Qt6 6.8 REQUIRED COMPONENTS Widgets)   # Quick, QuickControls2 come global from HxUi

qt_add_library(hxidm_appmodels STATIC
    TaskListModel.h TaskListModel.cpp
    TaskFilterModel.h TaskFilterModel.cpp
    TaskFormat.h TaskFormat.cpp
    DemoTaskManager.h DemoTaskManager.cpp DemoTaskSeed.cpp
    DemoServices.h DemoServices.cpp
    AppController.h AppController.cpp
    AppSettings.h AppSettings.cpp
    PluginListModel.h PluginListModel.cpp
)
target_include_directories(hxidm_appmodels PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(hxidm_appmodels PUBLIC hxidm::contract Qt6::Core Qt6::Gui)

qt_add_executable(hxidm
    main.cpp
    TrayController.h TrayController.cpp
    Screenshooter.h Screenshooter.cpp
    wiring.h wiring.cpp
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
target_link_libraries(hxidm PRIVATE hxidm_appmodels Qt6::Widgets Qt6::Quick Qt6::QuickControls2)
hxui_link(hxidm)

if(HXIDM_BUILD_TESTS)
    qt_add_executable(tst_appmodels tests/tst_appmodels.cpp)
    target_link_libraries(tst_appmodels PRIVATE hxidm_appmodels Qt6::Test)
    add_test(NAME app_models COMMAND tst_appmodels)
    set_tests_properties(app_models PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()
