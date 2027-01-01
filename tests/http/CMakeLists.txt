qt_add_executable(tst_http_units tst_http_units.cpp)
target_link_libraries(tst_http_units PRIVATE hxidm_http Qt6::Test)
add_test(NAME http_units COMMAND tst_http_units)

qt_add_executable(tst_http_engine tst_http_engine.cpp RangeServer.h RangeServer.cpp)
target_link_libraries(tst_http_engine PRIVATE hxidm_http Qt6::Test Qt6::Network)
add_test(NAME http_engine COMMAND tst_http_engine)
set_tests_properties(http_engine PROPERTIES TIMEOUT 120)

qt_add_executable(tst_http_tls tst_http_tls.cpp H2Server.h H2Server.cpp)
target_link_libraries(tst_http_tls PRIVATE hxidm_http Qt6::Test Qt6::Network Qt6::HttpServer)
# throwaway self-signed certificate made at configure time, so no private key lives in the repository
find_program(HXIDM_OPENSSL openssl REQUIRED)
set(HXIDM_TEST_TLS_DIR "${CMAKE_CURRENT_BINARY_DIR}/tls")
if(NOT EXISTS "${HXIDM_TEST_TLS_DIR}/cert.pem")
    file(MAKE_DIRECTORY "${HXIDM_TEST_TLS_DIR}")
    execute_process(COMMAND "${HXIDM_OPENSSL}" req -x509 -newkey ec -pkeyopt ec_paramgen_curve:prime256v1 -nodes -days 3650
                            -subj "/CN=127.0.0.1" -addext "subjectAltName=IP:127.0.0.1,DNS:localhost"
                            -keyout "${HXIDM_TEST_TLS_DIR}/key.pem" -out "${HXIDM_TEST_TLS_DIR}/cert.pem"
                    RESULT_VARIABLE rc OUTPUT_QUIET ERROR_QUIET)
    if(NOT rc EQUAL 0)
        message(FATAL_ERROR "openssl could not make the test certificate")
    endif()
endif()
target_compile_definitions(tst_http_tls PRIVATE HXIDM_TEST_TLS_DIR="${HXIDM_TEST_TLS_DIR}")
add_test(NAME http_tls COMMAND tst_http_tls)
set_tests_properties(http_tls PROPERTIES TIMEOUT 180)
