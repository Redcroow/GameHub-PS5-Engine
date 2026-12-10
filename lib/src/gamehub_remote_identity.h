// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
#pragma once

#include <chiaki/session.h>
#include <string.h>

static inline bool gamehub_remote_mac_valid(const uint8_t mac[6])
{
    const uint8_t zero[6] = { 0 };
    return mac && memcmp(mac, zero, sizeof(zero)) != 0;
}

// Called under the session state mutex. A failed check must not modify
// either of the in-memory session keys. The persistent store is not involved.
static inline bool gamehub_apply_remote_registration(ChiakiSession *session, const ChiakiRegisteredHost *host)
{
    if(!host)
        return false;
    if(session->require_remote_mac &&
       (!session->connect_info.ps5 || session->auto_regist ||
        !chiaki_target_is_ps5(host->target) ||
        !gamehub_remote_mac_valid(session->expected_remote_mac) ||
        !gamehub_remote_mac_valid(host->server_mac) ||
        memcmp(session->expected_remote_mac, host->server_mac, 6) != 0))
        return false;
    memcpy(session->connect_info.morning, host->rp_key, sizeof(session->connect_info.morning));
    memcpy(session->connect_info.regist_key, host->rp_regist_key, sizeof(session->connect_info.regist_key));
    return true;
}
