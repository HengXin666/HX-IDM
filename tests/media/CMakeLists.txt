find_package(OpenSSL REQUIRED COMPONENTS Crypto)

function(hxidm_media_test name)
    qt_add_executable(${name} ${name}.cpp TestHttpServer.h MediaTestUtil.h rss_fixtures.h)
    target_link_libraries(${name} PRIVATE Qt6::Test Qt6::Network OpenSSL::Crypto ${ARGN})
    add_test(NAME media_${name} COMMAND ${name})
    set_tests_properties(media_${name} PROPERTIES TIMEOUT 60 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endfunction()

hxidm_media_test(tst_hls hxidm_media)
hxidm_media_test(tst_dash hxidm_media)
hxidm_media_test(tst_hooks hxidm_hooks)
hxidm_media_test(tst_rss hxidm_rss)
