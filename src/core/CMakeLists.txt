qt_add_library(hxidm_core STATIC types.cpp)
target_link_libraries(hxidm_core PUBLIC hxidm::contract Qt6::Sql Qt6::Network)
