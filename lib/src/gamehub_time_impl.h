// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#ifndef GAMEHUB_TIME_IMPL_H
#define GAMEHUB_TIME_IMPL_H

#include <stdint.h>

#define GAMEHUB_US_PER_SECOND UINT64_C(1000000)

static inline uint64_t gamehub_time_ticks_to_us(
    uint64_t ticks, uint64_t frequency)
{
    if(!frequency)
        return 0;

    const uint64_t seconds = ticks / frequency;
    const uint64_t remainder = ticks % frequency;

    if(seconds > UINT64_MAX / GAMEHUB_US_PER_SECOND)
        return 0;

    uint64_t fraction;

    if(remainder <= UINT64_MAX / GAMEHUB_US_PER_SECOND)
    {
        fraction = remainder * GAMEHUB_US_PER_SECOND / frequency;
    }
    else
    {
        // Exact overflow-safe conversion for extreme frequencies.
        uint64_t residue = 0;
        fraction = 0;

        for(uint64_t bit = UINT64_C(1) << 19; bit; bit >>= 1)
        {
            fraction *= 2;

            if(residue >= frequency - residue)
            {
                residue -= frequency - residue;
                ++fraction;
            }
            else
                residue += residue;

            if(GAMEHUB_US_PER_SECOND & bit)
            {
                if(residue >= frequency - remainder)
                {
                    residue -= frequency - remainder;
                    ++fraction;
                }
                else
                    residue += remainder;
            }
        }
    }

    const uint64_t base = seconds * GAMEHUB_US_PER_SECOND;

    if(fraction > UINT64_MAX - base)
        return 0;

    return base + fraction;
}

#endif
