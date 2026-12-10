// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

// The caller supplies a monotonic timestamp; repeated notifications must
// not renew the original wait budget.
static inline uint64_t gamehub_remote_remaining_ms(uint64_t deadline, uint64_t now)
{
    return now >= deadline ? 0 : deadline - now;
}

static inline int gamehub_remote_hex_digit(char c)
{
    if(c >= '0' && c <= '9') return c - '0';
    if(c >= 'a' && c <= 'f') return c - 'a' + 10;
    if(c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// Validate the entire input before changing the destination.
static inline bool gamehub_remote_decode_hex(const char *text, uint8_t *out, size_t count)
{
    if(!text || !out || count > SIZE_MAX / 2 || strlen(text) != count * 2)
        return false;
    for(size_t i = 0; i < count * 2; ++i)
        if(gamehub_remote_hex_digit(text[i]) < 0)
            return false;
    for(size_t i = 0; i < count; ++i)
        out[i] = (uint8_t)((gamehub_remote_hex_digit(text[2*i]) << 4) |
                           gamehub_remote_hex_digit(text[2*i+1]));
    return true;
}
