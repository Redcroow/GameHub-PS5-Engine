// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include <sdllogadapter.h>
#include <SDL_log.h>
#include <cstddef>

namespace GameHub
{
namespace
{
    // Conservative application limit, independent of SDL.
    // Reject the historical SDL truncation boundary.
    constexpr std::size_t MAX_ACCEPTED_SIZE = 4094;

    void SDLCALL SdlLogCallback(
        void *userdata,
        int category,
        SDL_LogPriority priority,
        const char *message
    ) noexcept
    {
        if(!message || !message[0])
            return;

        ChiakiLogLevel level;

        switch(priority)
        {
        case SDL_LOG_PRIORITY_VERBOSE:
            level = CHIAKI_LOG_VERBOSE;
            break;

        case SDL_LOG_PRIORITY_DEBUG:
            level = CHIAKI_LOG_DEBUG;
            break;

        case SDL_LOG_PRIORITY_INFO:
            level = CHIAKI_LOG_INFO;
            break;

        case SDL_LOG_PRIORITY_WARN:
            level = CHIAKI_LOG_WARNING;
            break;

        case SDL_LOG_PRIORITY_ERROR:
        case SDL_LOG_PRIORITY_CRITICAL:
            level = CHIAKI_LOG_ERROR;
            break;

        default:
            return;
        }

        // Validate without copying or truncating the message.
        // Never forward multiline or control-character payloads.
        std::size_t length = 0;

        while(message[length] != '\0')
        {
            if(length >= MAX_ACCEPTED_SIZE)
                return;

            const auto c =
                static_cast<unsigned char>(message[length]);

            if((c < 32 && c != '\t') || c == 127)
                return;

            ++length;
        }

        // SDL has already applied its priority threshold.
        // Do not call SDL logging APIs from this callback.
        // Never invoke the original unfiltered callback.
        chiaki_log(
            static_cast<ChiakiLog *>(userdata),
            level,
            "[SDL category=%d] %s",
            category,
            message
        );
    }
}

void InstallSdlLogAdapter(
    ChiakiLog *destination
) noexcept
{
    SDL_LogSetOutputFunction(
        SdlLogCallback,
        destination
    );
}

} // namespace GameHub
