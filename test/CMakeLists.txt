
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

# GameHub video sequence loss regression tests.
add_executable(gamehub-video-loss-test
    gamehub_video_loss_test.c
)

target_include_directories(gamehub-video-loss-test
    PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../lib/include"
)

target_compile_features(gamehub-video-loss-test
    PRIVATE c_std_11
)

add_test(NAME gamehub-video-loss
         COMMAND gamehub-video-loss-test)

# GameHub VideoReceiver integration tests with isolated transport.
add_executable(gamehub-video-receiver-test
    gamehub_video_receiver_test.c
    ../lib/src/videoreceiver.c
)

target_compile_features(gamehub-video-receiver-test
    PRIVATE c_std_11
)

target_compile_definitions(gamehub-video-receiver-test PRIVATE
    stream_connection_send_corrupt_frame=gamehub_test_send_corrupt_frame
    stream_connection_send_idr_request=gamehub_test_send_idr_request
    chiaki_time_now_monotonic_us=gamehub_test_time_now_monotonic_us
)

target_link_libraries(gamehub-video-receiver-test
    PRIVATE chiaki-lib
)

add_test(NAME gamehub-video-receiver
         COMMAND gamehub-video-receiver-test)

set_tests_properties(gamehub-video-receiver PROPERTIES
    TIMEOUT 20
)

# GameHub FFmpeg decoder telemetry tests with controlled codec outcomes.
if(CHIAKI_ENABLE_FFMPEG_DECODER)
    add_library(gamehub-ffmpeg-decoder-test-object OBJECT
        ../lib/src/ffmpegdecoder.c
    )

    target_compile_features(gamehub-ffmpeg-decoder-test-object
        PRIVATE c_std_11
    )

    target_compile_definitions(gamehub-ffmpeg-decoder-test-object PRIVATE
        avcodec_send_packet=gamehub_test_avcodec_send_packet
        avcodec_receive_frame=gamehub_test_avcodec_receive_frame
        av_packet_alloc=gamehub_test_av_packet_alloc
        av_frame_alloc=gamehub_test_av_frame_alloc
    )

    target_link_libraries(gamehub-ffmpeg-decoder-test-object PRIVATE
        chiaki-lib FFMPEG::avcodec FFMPEG::avutil
    )

    add_executable(gamehub-ffmpeg-decoder-telemetry-test
        gamehub_ffmpeg_decoder_telemetry_test.c
        $<TARGET_OBJECTS:gamehub-ffmpeg-decoder-test-object>
    )

    target_compile_features(gamehub-ffmpeg-decoder-telemetry-test
        PRIVATE c_std_11
    )

    target_link_libraries(gamehub-ffmpeg-decoder-telemetry-test PRIVATE
        chiaki-lib FFMPEG::avcodec FFMPEG::avutil
    )

    add_test(NAME gamehub-ffmpeg-decoder-telemetry
             COMMAND gamehub-ffmpeg-decoder-telemetry-test)

    set_tests_properties(gamehub-ffmpeg-decoder-telemetry PROPERTIES
        TIMEOUT 20
    )
endif()

# Native telemetry snapshot and lifetime regression tests.
if(CHIAKI_ENABLE_FFMPEG_DECODER)
    find_package(Threads REQUIRED)
    add_executable(gamehub-native-snapshot-test gamehub_native_snapshot_test.cpp)
    target_compile_features(gamehub-native-snapshot-test PRIVATE cxx_std_17)
    target_link_libraries(gamehub-native-snapshot-test PRIVATE
        chiaki-lib FFMPEG::avcodec FFMPEG::avutil Threads::Threads)
    add_test(NAME gamehub-native-snapshot COMMAND gamehub-native-snapshot-test)
    set_tests_properties(gamehub-native-snapshot PROPERTIES TIMEOUT 30)
endif()
