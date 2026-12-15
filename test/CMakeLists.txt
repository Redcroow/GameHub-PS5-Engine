
add_library(munit "${CMAKE_CURRENT_SOURCE_DIR}/munit/munit.c")
target_include_directories(munit PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/munit")

# MinGW's tmpfile() fails in some Windows/MSYS environments. MUnit uses it
# only to buffer test stderr, so disable that optional capture on Windows.
if(WIN32)
	target_compile_definitions(munit PRIVATE MUNIT_NO_BUFFER)
endif()

set(CHIAKI_UNIT_SOURCES
				main.c
				http.c
				rpcrypt.c
				gkcrypt.c
				takion.c
				seqnum.c
				keystate.c
				feedback.c
				reorderqueue.c
				fec.c
				test_log.c
				test_log.h
				bitstream.c
				regist.c)

if(NOT CHIAKI_LIB_ENABLE_MBEDTLS)
	list(APPEND CHIAKI_UNIT_SOURCES aia.c)
endif()

if(CHIAKI_ENABLE_FFMPEG_DECODER)
	list(APPEND CHIAKI_UNIT_SOURCES ffmpegdecoder.c)
endif()

add_executable(chiaki-unit ${CHIAKI_UNIT_SOURCES})
add_test(NAME unit COMMAND chiaki-unit)

target_link_libraries(chiaki-unit chiaki-lib munit)

if(CHIAKI_ENABLE_FFMPEG_DECODER)
	target_link_libraries(chiaki-unit FFMPEG::avcodec FFMPEG::avutil)

    add_executable(gamehub-ffmpeg-fallback-test gamehub_ffmpeg_fallback_test.c)
    target_link_libraries(gamehub-ffmpeg-fallback-test PRIVATE
        chiaki-lib FFMPEG::avcodec FFMPEG::avutil)
    add_test(NAME gamehub-ffmpeg-fallback COMMAND gamehub-ffmpeg-fallback-test)
endif()


# GameHub native binary log security tests.
add_executable(gamehub-hexdump-test
    gamehub_hexdump_test.c
)

target_link_libraries(gamehub-hexdump-test
    PRIVATE chiaki-lib
)

add_test(NAME gamehub-hexdump
         COMMAND gamehub-hexdump-test)

# GameHub native logging filter tests.
add_executable(gamehub-log-filter-test
    gamehub_log_filter_test.c
)

target_link_libraries(gamehub-log-filter-test
    PRIVATE chiaki-lib
)

add_test(NAME gamehub-log-filter
         COMMAND gamehub-log-filter-test)

set_tests_properties(gamehub-log-filter PROPERTIES
    FAIL_REGULAR_EXPRESSION "FAKE_NATIVE_SECRET;DROP_TEST_MESSAGE"
)

if(CHIAKI_ENABLE_GUI)
    add_test(NAME gamehub-psn-remote-matching-test
        COMMAND $<TARGET_FILE:gamehub-psn-remote-matching-test>)
endif()

add_executable(gamehub-remote-identity-test gamehub_remote_identity_test.c)
target_link_libraries(gamehub-remote-identity-test PRIVATE chiaki-lib)
add_test(NAME gamehub-remote-identity COMMAND gamehub-remote-identity-test)

# Deterministic tests of the internal remote negotiation wait implementation.
add_executable(gamehub-remote-wait-test gamehub_remote_wait_test.c)
add_test(NAME gamehub-remote-wait COMMAND gamehub-remote-wait-test)

# GameHub monotonic clock and overflow regression tests.
add_executable(gamehub-time-test gamehub_time_test.c)
target_link_libraries(gamehub-time-test PRIVATE chiaki-lib)
add_test(NAME gamehub-monotonic-time COMMAND gamehub-time-test)
