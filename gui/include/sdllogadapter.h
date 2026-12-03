// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#ifndef GAMEHUB_SDLLOGADAPTER_H
#define GAMEHUB_SDLLOGADAPTER_H

#include <chiaki/log.h>

namespace GameHub
{
    // Install during startup, after native log protection.
    // The destination must outlive all SDL logging.
    void InstallSdlLogAdapter(
        ChiakiLog *destination = nullptr
    ) noexcept;
}

#endif // GAMEHUB_SDLLOGADAPTER_H
