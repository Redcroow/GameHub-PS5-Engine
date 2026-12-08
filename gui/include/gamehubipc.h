// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
#pragma once

namespace GameHub
{
// First integration step: reserve stdout for IPC before engine initialization.
class IpcBootstrap final
{
public:
    IpcBootstrap() = default;
    ~IpcBootstrap();
    IpcBootstrap(const IpcBootstrap &) = delete;
    IpcBootstrap &operator=(const IpcBootstrap &) = delete;

    bool Prepare() noexcept;
    bool ReportBootstrap() const noexcept;

private:
    void *output = nullptr;
};
}
