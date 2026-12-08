// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
#include <gamehubipc.h>
#include <cstdio>

#ifdef _WIN32
#include <windows.h>
#include <io.h>
#endif

namespace GameHub
{
IpcBootstrap::~IpcBootstrap()
{
#ifdef _WIN32
    if(output)
        CloseHandle(output);
#endif
}

bool IpcBootstrap::Prepare() noexcept
{
#ifdef _WIN32
    if(output)
        return false;

    const HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
    const HANDLE original_output = GetStdHandle(STD_OUTPUT_HANDLE);
    const HANDLE logs = GetStdHandle(STD_ERROR_HANDLE);
    if(GetFileType(input) != FILE_TYPE_PIPE ||
       GetFileType(original_output) != FILE_TYPE_PIPE ||
       GetFileType(logs) != FILE_TYPE_PIPE || original_output == logs)
        return false;

    // Keep a private, non-inheritable copy of the original protocol pipe.
    HANDLE protocol = nullptr;
    if(!DuplicateHandle(GetCurrentProcess(), original_output,
                        GetCurrentProcess(), &protocol, 0, FALSE,
                        DUPLICATE_SAME_ACCESS))
        return false;
    output = protocol;

    if(!SetHandleInformation(input, HANDLE_FLAG_INHERIT, 0) ||
       !SetHandleInformation(original_output, HANDLE_FLAG_INHERIT, 0))
        return false;

    // Redirect both the C runtime stdout and the Win32 standard output.
    // Existing log filtering remains installed by main.cpp as before.
    const int out_fd = _fileno(stdout);
    const int err_fd = _fileno(stderr);
    if(out_fd < 0 || err_fd < 0 || out_fd == err_fd ||
       _dup2(err_fd, out_fd) != 0)
        return false;

    const auto redirected = reinterpret_cast<HANDLE>(_get_osfhandle(out_fd));
    if(GetFileType(redirected) != FILE_TYPE_PIPE ||
       !SetStdHandle(STD_OUTPUT_HANDLE, redirected))
        return false;

    return true;
#else
    return false; // Linux transport has not been implemented yet.
#endif
}

bool IpcBootstrap::ReportBootstrap() const noexcept
{
#ifdef _WIN32
    if(!output)
        return false;

    // A fixed, non-sensitive diagnostic checks the legacy stdout route.
    if(std::fputs("GameHub IPC bootstrap diagnostic\n", stdout) == EOF ||
       std::fflush(stdout) != 0)
        return false;

    // This is a probe event, not a ready signal for a running command server.
    constexpr char message[] =
        "{\"type\":\"event\",\"event\":\"engine.bootstrap\","
        "\"data\":{\"version\":1}}\n";
    DWORD written = 0;
    return WriteFile(output, message, sizeof(message) - 1, &written, nullptr)
        && written == sizeof(message) - 1;
#else
    return false;
#endif
}
}
