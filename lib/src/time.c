// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include <chiaki/time.h>
#include "gamehub_time_impl.h"

#include <time.h>

#ifdef _WIN32
#include <windows.h>
#endif

CHIAKI_EXPORT uint64_t chiaki_time_now_monotonic_us()
{
#ifdef _WIN32
    LARGE_INTEGER frequency;
    LARGE_INTEGER counter;

    if(!QueryPerformanceFrequency(&frequency) ||
       frequency.QuadPart <= 0)
        return 0;

    if(!QueryPerformanceCounter(&counter) ||
       counter.QuadPart < 0)
        return 0;

    return gamehub_time_ticks_to_us(
        (uint64_t)counter.QuadPart,
        (uint64_t)frequency.QuadPart);
#else
    struct timespec time;

    if(clock_gettime(CLOCK_MONOTONIC, &time) != 0 ||
       time.tv_sec < 0)
        return 0;

    const uint64_t seconds = (uint64_t)time.tv_sec;
    const uint64_t fraction = (uint64_t)time.tv_nsec / 1000;

    if(seconds > (UINT64_MAX - fraction) / GAMEHUB_US_PER_SECOND)
        return 0;

    return seconds * GAMEHUB_US_PER_SECOND + fraction;
#endif
}
