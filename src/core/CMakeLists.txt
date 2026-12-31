qt_add_library(hxidm_core STATIC
    core.h core.cpp
    Log.h Log.cpp
    TaskStateMachine.h TaskStateMachine.cpp
    RegistryImpl.h RegistryImpl.cpp
    TokenBucketBandwidth.h TokenBucketBandwidth.cpp
    SpecJson.h SpecJson.cpp
    Store.h Store.cpp
    Settings.h
    Cron.h Cron.cpp
    SourceParser.h SourceParser.cpp
    SeriesGrouping.h SeriesGrouping.cpp
    TaskExport.h TaskExport.cpp
    ResolvedItems.h ResolvedItems.cpp
    MultiJob.h MultiJob.cpp
    QuitOnSignal.h QuitOnSignal.cpp
    TaskManagerImpl.h TaskManagerImpl.cpp TaskPipeline.cpp TaskScheduler.cpp)
target_include_directories(hxidm_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(hxidm_core PUBLIC hxidm::contract Qt6::Sql Qt6::Network)
