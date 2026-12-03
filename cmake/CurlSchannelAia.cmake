# Apply the tracked extension to a build-local copy, leaving the submodule clean.
find_package(Git REQUIRED)
set(_aia_patch "${CMAKE_CURRENT_LIST_DIR}/curl-schannel-aia.patch")
set(CHIAKI_CURL_SOURCE_DIR "${CMAKE_CURRENT_BINARY_DIR}/curl-patched-source")
file(COPY "${CMAKE_CURRENT_SOURCE_DIR}/curl/"
    DESTINATION "${CHIAKI_CURL_SOURCE_DIR}" PATTERN ".git" EXCLUDE)
# Refresh patch inputs even if the previous patched copy has newer timestamps.
foreach(_input include/curl/curl.h lib/vtls/schannel_verify.c)
    configure_file("${CMAKE_CURRENT_SOURCE_DIR}/curl/${_input}"
        "${CHIAKI_CURL_SOURCE_DIR}/${_input}" COPYONLY)
endforeach()
execute_process(COMMAND "${GIT_EXECUTABLE}" apply --unsafe-paths
    "--directory=${CHIAKI_CURL_SOURCE_DIR}" --check "${_aia_patch}"
    WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
    RESULT_VARIABLE _can_apply)
if(NOT _can_apply EQUAL 0)
    message(FATAL_ERROR "Bundled curl does not match the Schannel AIA patch")
endif()
execute_process(COMMAND "${GIT_EXECUTABLE}" apply --unsafe-paths
    "--directory=${CHIAKI_CURL_SOURCE_DIR}" "${_aia_patch}"
    WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
    RESULT_VARIABLE _apply_result)
if(NOT _apply_result EQUAL 0)
    message(FATAL_ERROR "Failed to apply the Schannel AIA patch")
endif()


# GameHub: verify that both patch inputs were actually modified.
# Git apply may silently skip paths when invoked from a subdirectory.
foreach(_input include/curl/curl.h lib/vtls/schannel_verify.c)
    file(SHA256
        "${CMAKE_CURRENT_SOURCE_DIR}/curl/${_input}"
        _original_hash)
    file(SHA256
        "${CHIAKI_CURL_SOURCE_DIR}/${_input}"
        _patched_hash)

    if("${_original_hash}" STREQUAL "${_patched_hash}")
        message(FATAL_ERROR
            "Schannel AIA patch was not applied to ${_input}")
    endif()
endforeach()

# Verify that the complete patch can be reversed.
execute_process(COMMAND "${GIT_EXECUTABLE}" apply --unsafe-paths
    "--directory=${CHIAKI_CURL_SOURCE_DIR}"
    --reverse --check "${_aia_patch}"
    WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
    RESULT_VARIABLE _verify_result)

if(NOT "${_verify_result}" STREQUAL "0")
    message(FATAL_ERROR
        "Schannel AIA patch verification failed")
endif()

message(STATUS "Schannel AIA patch verified")
