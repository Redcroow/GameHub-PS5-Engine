
set(CMAKE_INCLUDE_CURRENT_DIR ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

if(APPLE)
	enable_language(OBJCXX)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Concurrent Svg Qml Quick Widgets)
if(Qt6_VERSION VERSION_GREATER_EQUAL "6.10.0")
	find_package(Qt6 REQUIRED COMPONENTS GuiPrivate)
endif()

find_package(Qt6 COMPONENTS WebEngineQuick)
find_package(Qt6 COMPONENTS DBus)

if(WIN32)
	add_definitions(-DWIN32_LEAN_AND_MEAN)
endif()

find_package(Qt6 REQUIRED COMPONENTS Network)

set(SOURCE_FILES
	include/exception.h
	src/main.cpp
	include/gamehubipc.h
	src/gamehubipc.cpp
    include/psnauthflow.h
    include/psnauthservice.h
    src/psnauthservice.cpp
    include/psnremotematching.h
    include/psnremotediscovery.h
    src/psnremotediscovery.cpp
    include/ps5registrationservice.h
    src/ps5registrationservice.cpp
	include/discoverymanager.h
	src/discoverymanager.cpp
	include/unicastdiscovery.h
	src/unicastdiscovery.cpp
	include/streamsession.h
	src/streamsession.cpp
	include/sessionlog.h
	src/sessionlog.cpp
	include/settings.h
	src/settings.cpp
	include/host.h
	src/host.cpp
	res/resources.qrc
	include/controllermanager.h
	src/controllermanager.cpp
	include/psnaccountid.h
	src/psnaccountid.cpp
	include/psntoken.h
	src/psntoken.cpp
	include/jsonrequester.h
	src/jsonrequester.cpp
	src/qml/qml.qrc
	include/qmlmainwindow.h
	src/qmlmainwindow.cpp
	include/qmlbackend.h
	src/qmlbackend.cpp
	include/qmlcontroller.h
	src/qmlcontroller.cpp
	include/qmlsettings.h
	src/qmlsettings.cpp
	include/qmlsvgprovider.h
	src/qmlsvgprovider.cpp
	include/systemdinhibit.h
	src/systemdinhibit.cpp
	)
set(RESOURCE_FILES "")

if(APPLE)
	list(APPEND RESOURCE_FILES "chiaking.icns")
elseif(WIN32)
	configure_file(
		${CMAKE_CURRENT_SOURCE_DIR}/chiaking.rc.in
		${CMAKE_CURRENT_SOURCE_DIR}/chiaking.rc
		@ONLY)
	list(APPEND RESOURCE_FILES "chiaking.rc")
endif()

if(CHIAKI_ENABLE_STEAMDECK_NATIVE AND LINUX)
	list(APPEND SOURCE_FILES
		include/sdinputcontext.h
		src/sdinputcontext.cpp
	)
endif()

if(APPLE)
	list(APPEND SOURCE_FILES
		include/macMicPermission.h
		src/macMicPermission.m
		include/macWakeSleep.h
		src/macWakeSleep.cpp
	)
elseif(WIN32)
	list(APPEND SOURCE_FILES
		include/windowsWakeSleep.h
		src/windowsWakeSleep.cpp
	)
endif()

# GameHub shared log sanitization module.
# GameHub secure storage.
add_library(gamehub-secure-storage STATIC
    include/securestorage.h
    src/securestorage.cpp
)

target_include_directories(gamehub-secure-storage
    PUBLIC include
)

target_link_libraries(gamehub-secure-storage
    PUBLIC Qt::Core
)

if(WIN32)
    target_link_libraries(gamehub-secure-storage PRIVATE crypt32)
endif()

add_library(gamehub-log-sanitizer STATIC
    include/logsanitizer.h
    src/logsanitizer.cpp
)

target_include_directories(gamehub-log-sanitizer
    PUBLIC include
)

target_link_libraries(gamehub-log-sanitizer
    PUBLIC Qt::Core
    PRIVATE chiaki-lib
)

# GameHub FFmpeg logging adapter.
add_library(gamehub-ffmpeg-logs STATIC
    include/ffmpeglogadapter.h
    src/ffmpeglogadapter.cpp
)

target_include_directories(gamehub-ffmpeg-logs
    PUBLIC include
)

target_link_libraries(gamehub-ffmpeg-logs
    PUBLIC chiaki-lib
    PRIVATE FFMPEG::avutil
)

# GameHub SDL logging adapter.
add_library(gamehub-sdl-logs STATIC
    include/sdllogadapter.h
    src/sdllogadapter.cpp
)

target_include_directories(gamehub-sdl-logs
    PUBLIC include
)

target_link_libraries(gamehub-sdl-logs
    PUBLIC chiaki-lib
    PRIVATE SDL2::SDL2
)

add_executable(chiaki WIN32
		${RESOURCE_FILES}
		${SOURCE_FILES}
)
target_include_directories(chiaki PRIVATE include)

add_library(placebo-libav-impl src/libav_impl.c)
target_link_libraries(placebo-libav-impl PkgConfig::LIBPLACEBO FFMPEG::avcodec FFMPEG::avutil FFMPEG::avformat)
target_link_libraries(chiaki PkgConfig::LIBPLACEBO placebo-libav-impl)

target_link_libraries(chiaki
    chiaki-lib
    gamehub-secure-storage
    gamehub-log-sanitizer
    gamehub-ffmpeg-logs
    gamehub-sdl-logs
)
if(CHIAKI_ENABLE_CLI)
	add_definitions(-DCHIAKI_ENABLE_CLI)
	target_link_libraries(chiaki chiaki-cli-lib)
endif()

target_link_libraries(chiaki Qt::Core Qt::Gui Qt::GuiPrivate Qt::Concurrent Qt::Svg Qt::Qml Qt::Quick Qt::Widgets Qt::Network)
if (${Qt6DBus_FOUND} AND NOT WIN32)
	target_link_libraries(chiaki Qt::DBus)
if (NOT APPLE)
	target_compile_definitions(chiaki PRIVATE CHIAKI_HAVE_DBUS)
endif()
endif()
if (${Qt6WebEngineQuick_FOUND})
	target_link_libraries(chiaki Qt::WebEngineQuick)
	target_compile_definitions(chiaki PRIVATE CHIAKI_HAVE_WEBENGINE)
endif()
target_link_libraries(chiaki SDL2::SDL2)
if(CHIAKI_ENABLE_SPEEX)
  target_link_libraries(chiaki PkgConfig::SpeexDSP)
  target_compile_definitions(chiaki PRIVATE CHIAKI_GUI_ENABLE_SPEEX)
endif()
if(CHIAKI_GUI_ENABLE_SDL_GAMECONTROLLER)
	target_compile_definitions(chiaki PRIVATE CHIAKI_GUI_ENABLE_SDL_GAMECONTROLLER)
endif()
if(CHIAKI_ENABLE_SETSU)
	target_link_libraries(chiaki setsu)
	target_compile_definitions(chiaki PRIVATE CHIAKI_GUI_ENABLE_SETSU)
endif()
if(CHIAKI_ENABLE_STEAMDECK_NATIVE)
	target_link_libraries(chiaki sdeck)
	target_compile_definitions(chiaki PRIVATE QT_STATICPLUGIN CHIAKI_GUI_ENABLE_STEAMDECK_NATIVE)
endif()
if(CHIAKI_ENABLE_STEAM_SHORTCUT)
	target_link_libraries(chiaki cpp-steam-tools)
	target_compile_definitions(chiaki PRIVATE CHIAKI_GUI_ENABLE_STEAM_SHORTCUT)
endif()
if(NOT CHIAKI_ENABLE_FFMPEG_DECODER)
	message(FATAL_ERROR "Chiaki GUI requires CHIAKI_ENABLE_FFMPEG_DECODER=ON")
endif()
if(APPLE)
	target_link_libraries(chiaki "-framework AVFoundation" "-framework IOKit")
endif()

# set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fanalyzer")
set_target_properties(chiaki PROPERTIES
		MACOSX_BUNDLE TRUE
		MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/MacOSXBundleInfo.plist.in"
		MACOSX_BUNDLE_BUNDLE_NAME chiaki-ng
		MACOSX_BUNDLE_BUNDLE_VERSION ${CHIAKI_VERSION}
		MACOSX_BUNDLE_COPYRIGHT "thestr4ng3r (AGPLv3)"
		MACOSX_BUNDLE_GUI_IDENTIFIER "org.streetpea.chiaking"
		MACOSX_BUNDLE_ICON_FILE chiaking.icns
		RESOURCE "${RESOURCE_FILES}")

install(TARGETS chiaki
		RUNTIME DESTINATION bin
		BUNDLE DESTINATION bin)
install(FILES chiaking.desktop DESTINATION share/applications)
install(FILES chiaking.png DESTINATION share/icons/hicolor/512x512/apps)
install(FILES io.github.streetpea.Chiaki4deck.appdata.xml DESTINATION share/metainfo)


# GameHub-specific security regression tests.
if(CHIAKI_ENABLE_TESTS)

    add_executable(gamehub-dpapi-isolation-test
        tests/dpapi_isolation_test.cpp
    )

    target_link_libraries(gamehub-dpapi-isolation-test
        PRIVATE gamehub-secure-storage
    )

    add_executable(gamehub-secure-storage-test
        tests/securestorage_test.cpp
    )

    target_link_libraries(gamehub-secure-storage-test
        PRIVATE gamehub-secure-storage
    )

    add_executable(gamehub-unicast-discovery-test
        tests/unicast_discovery_test.cpp
        include/unicastdiscovery.h
        src/unicastdiscovery.cpp
    )

    target_include_directories(gamehub-unicast-discovery-test PRIVATE include)
    target_link_libraries(gamehub-unicast-discovery-test
        PRIVATE Qt::Core Qt::Network chiaki-lib
    )
    if(WIN32)
        target_link_libraries(gamehub-unicast-discovery-test PRIVATE ws2_32)
    endif()

    add_executable(gamehub-discovery-merge-test
        tests/discovery_merge_test.cpp
        include/discoverymanager.h
        src/discoverymanager.cpp
        include/unicastdiscovery.h
        src/unicastdiscovery.cpp
        include/settings.h
        src/settings.cpp
        include/host.h
        src/host.cpp
    )

    target_include_directories(gamehub-discovery-merge-test
        PRIVATE include
    )

    target_link_libraries(gamehub-discovery-merge-test
        PRIVATE
        gamehub-secure-storage
        Qt::Core
        Qt::Gui
        Qt::Network
        chiaki-lib
        SDL2::SDL2
        PkgConfig::LIBPLACEBO
    )

    if(WIN32)
        target_link_libraries(gamehub-discovery-merge-test
            PRIVATE iphlpapi ws2_32
        )
    endif()

    add_executable(gamehub-console-dissociation-test
        tests/console_dissociation_test.cpp
        include/settings.h
        src/settings.cpp
        include/host.h
        src/host.cpp
    )

    target_include_directories(gamehub-console-dissociation-test
        PRIVATE include
    )

    target_link_libraries(gamehub-console-dissociation-test
        PRIVATE
        gamehub-secure-storage
        Qt::Core
        Qt::Gui
        chiaki-lib
        SDL2::SDL2
        PkgConfig::LIBPLACEBO
    )

    # Manual IPC integration fixture; never built by default or installed.
    if(WIN32)
        add_executable(gamehub-ipc-registration-fixture EXCLUDE_FROM_ALL
            tests/ipc_registration_fixture.cpp
            include/settings.h
            src/settings.cpp
            include/host.h
            src/host.cpp
        )
        target_include_directories(gamehub-ipc-registration-fixture PRIVATE include)
        target_link_libraries(gamehub-ipc-registration-fixture PRIVATE
            gamehub-secure-storage
            Qt::Core
            Qt::Gui
            chiaki-lib
            SDL2::SDL2
            PkgConfig::LIBPLACEBO
        )
    endif()

    if(WIN32 AND NOT CHIAKI_USE_SYSTEM_CURL AND NOT CHIAKI_LIB_ENABLE_MBEDTLS)
        add_executable(gamehub-schannel-tls-test tests/schannel_tls_test.c)
        target_link_libraries(gamehub-schannel-tls-test PRIVATE chiaki-lib)
    endif()

    add_executable(gamehub-qt-tls-test
        tests/qt_tls_test.cpp
        include/jsonrequester.h
        src/jsonrequester.cpp
    )

    target_include_directories(gamehub-qt-tls-test
        PRIVATE include
    )

    target_link_libraries(gamehub-qt-tls-test
        PRIVATE Qt::Core Qt::Network
    )

    add_executable(gamehub-psn-credentials-test
        tests/psn_credentials_test.cpp
        tests/psn_auth_flow_checks.h
        tests/ps5_registration_checks.h
        include/ps5registrationservice.h
        src/ps5registrationservice.cpp
        include/psnauthflow.h
        include/psnauthservice.h
        src/psnauthservice.cpp
        include/psnaccountid.h
        src/psnaccountid.cpp
        include/psntoken.h
        src/psntoken.cpp
        include/jsonrequester.h
        src/jsonrequester.cpp
        include/settings.h
        src/settings.cpp
        include/host.h
        src/host.cpp
    )

    target_include_directories(gamehub-psn-credentials-test
        PRIVATE include
    )

    target_link_libraries(gamehub-psn-credentials-test
        PRIVATE
        gamehub-secure-storage
        Qt::Core
        Qt::Gui
        Qt::Network
        chiaki-lib
        SDL2::SDL2
        PkgConfig::LIBPLACEBO
    )

    add_executable(gamehub-psn-error-test
        tests/psn_error_test.cpp
        include/psnaccountid.h
        src/psnaccountid.cpp
        include/psntoken.h
        src/psntoken.cpp
        include/jsonrequester.h
        src/jsonrequester.cpp
        include/settings.h
        src/settings.cpp
        include/host.h
        src/host.cpp
    )

    target_include_directories(gamehub-psn-error-test
        PRIVATE include
    )

    target_link_libraries(gamehub-psn-error-test
        PRIVATE
        gamehub-secure-storage
        Qt::Core
        Qt::Gui
        Qt::Network
        chiaki-lib
        SDL2::SDL2
        PkgConfig::LIBPLACEBO
    )
endif()


# GameHub per-session decoder telemetry tests.
if(CHIAKI_ENABLE_TESTS)
    find_package(Threads REQUIRED)

    add_executable(gamehub-decoder-telemetry-test
        tests/decoder_telemetry_test.cpp
    )
    target_compile_features(
        gamehub-decoder-telemetry-test PRIVATE cxx_std_17
    )
    target_link_libraries(
        gamehub-decoder-telemetry-test PRIVATE Threads::Threads
    )
endif()

# GameHub pipeline snapshot tests.
if(CHIAKI_ENABLE_TESTS)
    add_executable(gamehub-pipeline-snapshot-test tests/pipeline_snapshot_test.cpp)
    target_compile_features(gamehub-pipeline-snapshot-test PRIVATE cxx_std_17)
    target_link_libraries(gamehub-pipeline-snapshot-test PRIVATE Threads::Threads)
endif()

# GameHub Qt frame dispatch and FFmpeg ownership tests.
if(CHIAKI_ENABLE_TESTS)
    add_executable(gamehub-frame-dispatch-integration-test
        tests/frame_dispatch_integration_test.cpp
        src/gamehub_owned_frame.h
    )

    target_compile_features(
        gamehub-frame-dispatch-integration-test
        PRIVATE cxx_std_17
    )

    target_link_libraries(gamehub-frame-dispatch-integration-test
        PRIVATE
        Qt::Core
        chiaki-lib
        FFMPEG::avcodec
        FFMPEG::avutil
    )
endif()

# GameHub mandatory session log sanitization tests.
if(CHIAKI_ENABLE_TESTS)
    add_executable(gamehub-session-log-test
        tests/session_log_test.cpp
        include/sessionlog.h
        src/sessionlog.cpp
    )

    target_include_directories(gamehub-session-log-test
        PRIVATE include
    )

    target_link_libraries(gamehub-session-log-test
        PRIVATE
        Qt::Core
        chiaki-lib
        gamehub-log-sanitizer
    )
endif()

# GameHub native logging integration tests.
if(CHIAKI_ENABLE_TESTS)
    find_package(Threads REQUIRED)

    add_executable(gamehub-qt-log-test
        tests/qt_log_test.cpp
    )
    target_link_libraries(gamehub-qt-log-test PRIVATE
        Qt::Core
        chiaki-lib
        gamehub-log-sanitizer
        Threads::Threads
    )

    add_executable(gamehub-native-log-integration-test
        tests/native_log_integration_test.cpp
    )

    target_link_libraries(gamehub-native-log-integration-test
        PRIVATE
        Qt::Core
        chiaki-lib
        gamehub-log-sanitizer
        Threads::Threads
    )
endif()

# GameHub FFmpeg log protection tests.
if(CHIAKI_ENABLE_TESTS)
    add_executable(gamehub-ffmpeg-log-test
        tests/ffmpeg_log_test.cpp
    )

    target_link_libraries(gamehub-ffmpeg-log-test
        PRIVATE
        Qt::Core
        gamehub-log-sanitizer
        gamehub-ffmpeg-logs
        FFMPEG::avutil
        Threads::Threads
    )
endif()


if(CHIAKI_ENABLE_TESTS)
    add_executable(gamehub-psn-remote-matching-test tests/psn_remote_matching_test.cpp)
    target_include_directories(gamehub-psn-remote-matching-test PRIVATE include)
    target_link_libraries(gamehub-psn-remote-matching-test PRIVATE Qt::Core)
endif()

# GameHub SDL log protection tests.
if(CHIAKI_ENABLE_TESTS)
    add_executable(gamehub-sdl-log-test
        tests/sdl_log_test.cpp
    )

    target_link_libraries(gamehub-sdl-log-test
        PRIVATE
        Qt::Core
        gamehub-log-sanitizer
        gamehub-sdl-logs
        SDL2::SDL2
        Threads::Threads
    )
endif()

# GameHub versioned telemetry JSON contract.
if(CHIAKI_ENABLE_TESTS)
    add_executable(gamehub-telemetry-json-test tests/telemetry_json_test.cpp)
    target_compile_features(gamehub-telemetry-json-test PRIVATE cxx_std_17)
    target_link_libraries(gamehub-telemetry-json-test PRIVATE Qt::Core chiaki-lib FFMPEG::avcodec FFMPEG::avutil)
endif()
