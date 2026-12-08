// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
#pragma once

class QCoreApplication;
class Settings;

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
    int Run(QCoreApplication &app, Settings &settings) const;

private:
    void *output = nullptr;
};
}
