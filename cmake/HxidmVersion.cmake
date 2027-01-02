# The one version of HX-IDM: project(VERSION) in the root CMakeLists.txt plus a build id from git, computed at
# configure time into <build>/generated/hxidm/version.h (target hxidm::version). CMake configures again when
# HEAD moves (a commit, checkout or pull), so the build id never goes stale; without git it is "unknown".
#   HXIDM_VERSION       "0.2.0"                  project(VERSION)
#   HXIDM_BUILD_REV     "123"                    git rev-list --count HEAD ("" without git)
#   HXIDM_BUILD_COMMIT  "d2d3fc6"                git rev-parse --short=7 HEAD ("" without git)
#   HXIDM_BUILD_DIRTY   0 / 1                    uncommitted changes when CMake last configured
#   HXIDM_BUILD_ID      "r123+gd2d3fc6[.dirty]"  or "unknown"
#   HXIDM_VERSION_FULL  "0.2.0-r123+gd2d3fc6"    what --version, the About page and the APIs report
#   HXIDM_RELEASE       0 / 1                    -DHXIDM_RELEASE=ON (CI on a v* tag): HXIDM_VERSION_FULL is the plain
#                                                "0.2.0" and the sidebar shows no r<n>
option(HXIDM_RELEASE "Release build (a v* tag): report the plain project version, no git build id" OFF)
set(HXIDM_BUILD_REV "")
set(HXIDM_BUILD_COMMIT "")
set(HXIDM_BUILD_DIRTY 0)
set(HXIDM_BUILD_ID "unknown")

find_package(Git QUIET)
if(GIT_FOUND)
    execute_process(COMMAND ${GIT_EXECUTABLE} rev-parse --absolute-git-dir
                    WORKING_DIRECTORY ${PROJECT_SOURCE_DIR} OUTPUT_VARIABLE _git_dir
                    RESULT_VARIABLE _git_rc OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    if(_git_rc EQUAL 0 AND IS_DIRECTORY "${_git_dir}")
        execute_process(COMMAND ${GIT_EXECUTABLE} rev-list --count HEAD WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}
                        OUTPUT_VARIABLE HXIDM_BUILD_REV OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
        execute_process(COMMAND ${GIT_EXECUTABLE} rev-parse --short=7 HEAD WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}
                        OUTPUT_VARIABLE HXIDM_BUILD_COMMIT OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
        execute_process(COMMAND ${GIT_EXECUTABLE} status --porcelain --untracked-files=no
                        WORKING_DIRECTORY ${PROJECT_SOURCE_DIR} OUTPUT_VARIABLE _git_status ERROR_QUIET)
        if(NOT _git_status STREQUAL "")
            set(HXIDM_BUILD_DIRTY 1)
        endif()
        if(HXIDM_BUILD_REV AND HXIDM_BUILD_COMMIT)
            set(HXIDM_BUILD_ID "r${HXIDM_BUILD_REV}+g${HXIDM_BUILD_COMMIT}")
            if(HXIDM_BUILD_DIRTY)
                string(APPEND HXIDM_BUILD_ID ".dirty")
            endif()
        else()
            set(HXIDM_BUILD_REV "")
            set(HXIDM_BUILD_COMMIT "")
        endif()
        # configure again when HEAD moves: HEAD itself, the branch it points at, packed-refs
        set(_deps "${_git_dir}/HEAD")
        file(READ "${_git_dir}/HEAD" _head)
        if(_head MATCHES "^ref: ([^\n]+)")
            execute_process(COMMAND ${GIT_EXECUTABLE} rev-parse --git-common-dir WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}
                            OUTPUT_VARIABLE _common OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
            get_filename_component(_common "${_common}" ABSOLUTE BASE_DIR "${PROJECT_SOURCE_DIR}")
            foreach(_f "${_git_dir}/${CMAKE_MATCH_1}" "${_common}/${CMAKE_MATCH_1}" "${_common}/packed-refs")
                if(EXISTS "${_f}")
                    list(APPEND _deps "${_f}")
                endif()
            endforeach()
        endif()
        list(REMOVE_DUPLICATES _deps)
        set_property(DIRECTORY ${PROJECT_SOURCE_DIR} APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${_deps})
    endif()
endif()

set(HXIDM_VERSION "${PROJECT_VERSION}")
if(HXIDM_RELEASE)
    set(HXIDM_VERSION_FULL "${PROJECT_VERSION}")
    set(HXIDM_RELEASE_FLAG 1)
else()
    set(HXIDM_VERSION_FULL "${PROJECT_VERSION}-${HXIDM_BUILD_ID}")
    set(HXIDM_RELEASE_FLAG 0)
endif()
message(STATUS "HX-IDM ${HXIDM_VERSION_FULL}")

configure_file(${CMAKE_CURRENT_LIST_DIR}/version.h.in ${PROJECT_BINARY_DIR}/generated/hxidm/version.h @ONLY)
add_library(hxidm_version INTERFACE)
add_library(hxidm::version ALIAS hxidm_version)
target_include_directories(hxidm_version INTERFACE ${PROJECT_BINARY_DIR}/generated)
