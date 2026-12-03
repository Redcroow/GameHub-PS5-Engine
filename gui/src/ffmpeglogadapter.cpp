// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include <ffmpeglogadapter.h>

extern "C"
{
#include <libavutil/log.h>
}

#include <cstdarg>
#include <cstdio>
#include <cstring>

namespace GameHub
{
namespace
{
    ChiakiLog *log_destination = nullptr;

    constexpr size_t MAX_LOG_SIZE = 16 * 1024;

    ChiakiLogLevel MapLogLevel(int level) noexcept
    {
        if(level <= AV_LOG_ERROR)
            return CHIAKI_LOG_ERROR;

        if(level <= AV_LOG_WARNING)
            return CHIAKI_LOG_WARNING;

        if(level <= AV_LOG_INFO)
            return CHIAKI_LOG_INFO;

        if(level <= AV_LOG_VERBOSE)
            return CHIAKI_LOG_VERBOSE;

        return CHIAKI_LOG_DEBUG;
    }

    void FfmpegLogCallback(
        void *context,
        int level,
        const char *format,
        va_list args
    ) noexcept
    {
        (void)context;

        // Never forward incomplete log sequences.
        static thread_local bool dropping_fragment = false;

        if(level < 0)
            return;

        if(!format)
        {
            dropping_fragment = true;
            return;
        }

        // Do not forward truncated messages.
        char buffer[MAX_LOG_SIZE];

        va_list copied;
        va_copy(copied, args);

        const int written = std::vsnprintf(
            buffer,
            sizeof(buffer),
            format,
            copied
        );

        va_end(copied);

        if(written < 0 ||
            static_cast<size_t>(written) >= sizeof(buffer))
        {
            dropping_fragment = true;
            return;
        }

        if(written == 0)
            return;

        size_t length = static_cast<size_t>(written);

        const bool complete =
            buffer[length - 1] == '\n';

        if(dropping_fragment || !complete)
        {
            dropping_fragment = !complete;
            return;
        }

        // Remove the terminal newline and optional CR.
        --length;

        if(length > 0 && buffer[length - 1] == '\r')
            --length;

        // Reject multiline and embedded-NUL messages.
        if(std::memchr(buffer, '\n', length) ||
           std::memchr(buffer, '\r', length) ||
           std::memchr(buffer, '\0', length))
        {
            return;
        }

        if(length == 0)
            return;

        // Preserve the configured FFmpeg log threshold.
        if(level > av_log_get_level())
            return;

        buffer[length] = '\0';

        // Only the native pipeline may emit the message.
        // Never invoke FFmpeg's unfiltered default callback.
        chiaki_log(
            log_destination,
            MapLogLevel(level),
            "[FFmpeg] %s",
            buffer
        );
    }
}

void InstallFfmpegLogAdapter(
    ChiakiLog *destination
) noexcept
{
    log_destination = destination;
    av_log_set_callback(FfmpegLogCallback);
}

} // namespace GameHub
