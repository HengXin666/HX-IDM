# Each module adds tests/<module>/CMakeLists.txt; it is picked up here.
file(GLOB _test_dirs CONFIGURE_DEPENDS LIST_DIRECTORIES true ${CMAKE_CURRENT_SOURCE_DIR}/*)
foreach(d ${_test_dirs})
    if(IS_DIRECTORY ${d} AND EXISTS ${d}/CMakeLists.txt)
        add_subdirectory(${d})
    endif()
endforeach()
