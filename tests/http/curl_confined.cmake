# ctest http_curl_confined (#26): libcurl is reached only through src/engines/http/curlxx. Outside that
# directory no source under src/ may include <curl/curl.h>, call a curl_* function, or name a raw option,
# info or pause constant. CURLE_* codes stay usable for error classification.
# Usage: cmake -DSRC=<repo>/src -P curl_confined.cmake
file(GLOB_RECURSE files "${SRC}/*.h" "${SRC}/*.hpp" "${SRC}/*.cpp" "${SRC}/*.cc")
set(pattern "(#[ \t]*include[ \t]*<curl/|[^A-Za-z0-9_]curl_[a-z_]+[ \t]*\\(|CURL[A-Z]*OPT_|CURLINFO_|CURLPAUSE_|CURL_WRITEFUNC_|CURLPIPE_|CURL_HTTP_VERSION_|CURLSHOPT_|CURL_LOCK_)")
cmake_minimum_required(VERSION 3.24)
set(bad "")
foreach(f IN LISTS files)
    if(f MATCHES "/engines/http/curlxx/")
        continue()
    endif()
    file(STRINGS "${f}" lines REGEX "${pattern}")
    foreach(l IN LISTS lines)
        string(STRIP "${l}" l)
        string(APPEND bad "${f}: ${l}\n")
    endforeach()
endforeach()
if(bad)
    message(FATAL_ERROR "raw libcurl use outside src/engines/http/curlxx:\n${bad}")
endif()
list(LENGTH files n)
message(STATUS "curl confined: ${n} files checked")
