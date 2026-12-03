// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#ifndef GAMEHUB_FFMPEGLOGADAPTER_H
#define GAMEHUB_FFMPEGLOGADAPTER_H

#include <chiaki/log.h>

namespace GameHub
{
    // Install once during startup, after native log protection.
    // A custom destination must outlive all FFmpeg logging.
    void InstallFfmpegLogAdapter(
        ChiakiLog *destination = nullptr
    ) noexcept;
}

#endif // GAMEHUB_FFMPEGLOGADAPTER_H
