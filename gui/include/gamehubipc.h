// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
#pragma once

class QCoreApplication;

namespace GameHub
{
// Reserve stdout for IPC before engine initialization.
class IpcBootstrap final
{
public:
    IpcBootstrap() = default;
    ~IpcBootstrap();
    IpcBootstrap(const IpcBootstrap &) = delete;
    IpcBootstrap &operator=(const IpcBootstrap &) = delete;

    bool Prepare() noexcept;
    int Run(QCoreApplication &app) const;

private:
    void *output = nullptr;
};
}
