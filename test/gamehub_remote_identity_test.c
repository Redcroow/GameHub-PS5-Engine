// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
#include "../lib/src/gamehub_remote_identity.h"
#include <stdio.h>

#define CHECK(expr) do { if(!(expr)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #expr); return 1; } } while(0)

static bool keys_untouched(const ChiakiSession *session)
{
    const uint8_t zero[16] = {0};
    return memcmp(session->connect_info.morning, zero, sizeof(zero)) == 0 &&
        memcmp(session->connect_info.regist_key, zero, sizeof(zero)) == 0;
}

int main(void)
{
    const uint8_t mac[6] = { 1, 2, 3, 4, 5, 6 };
    const uint8_t other[6] = { 1, 2, 3, 4, 5, 7 };
    const uint8_t zero[6] = { 0 };
    ChiakiSession session = {0};
    ChiakiRegisteredHost host = {0};
    host.target = CHIAKI_TARGET_PS5_1;
    memcpy(host.server_mac, mac, sizeof(mac));
    memset(host.rp_key, 0x11, sizeof(host.rp_key));
    memset(host.rp_regist_key, 0x22, sizeof(host.rp_regist_key));
    CHECK(chiaki_session_require_remote_mac(NULL, mac) != CHIAKI_ERR_SUCCESS);
    CHECK(chiaki_session_require_remote_mac(&session, mac) != CHIAKI_ERR_SUCCESS);
    // Only the setter is invoked on this synthetic session. No socket or
    // mutex is used and no real holepunch handle is allocated or freed.
    session.holepunch_session = (ChiakiHolepunchSession)(void *)&session;
    CHECK(chiaki_session_require_remote_mac(&session, mac) != CHIAKI_ERR_SUCCESS);
    session.connect_info.ps5 = true;
    session.auto_regist = true;
    CHECK(chiaki_session_require_remote_mac(&session, mac) != CHIAKI_ERR_SUCCESS);
    session.auto_regist = false;
    CHECK(chiaki_session_require_remote_mac(&session, NULL) != CHIAKI_ERR_SUCCESS);
    CHECK(chiaki_session_require_remote_mac(&session, zero) != CHIAKI_ERR_SUCCESS);
    CHECK(chiaki_session_require_remote_mac(&session, mac) == CHIAKI_ERR_SUCCESS);
    CHECK(chiaki_session_require_remote_mac(&session, other) != CHIAKI_ERR_SUCCESS);
    CHECK(memcmp(session.expected_remote_mac, mac, sizeof(mac)) == 0);
    CHECK(!gamehub_apply_remote_registration(&session, NULL) && keys_untouched(&session));
    memcpy(host.server_mac, other, sizeof(other));
    CHECK(!gamehub_apply_remote_registration(&session, &host) && keys_untouched(&session));
    memcpy(host.server_mac, zero, sizeof(zero));
    CHECK(!gamehub_apply_remote_registration(&session, &host) && keys_untouched(&session));
    memcpy(host.server_mac, mac, sizeof(mac));
    host.target = CHIAKI_TARGET_PS4_10;
    CHECK(!gamehub_apply_remote_registration(&session, &host) && keys_untouched(&session));
    host.target = CHIAKI_TARGET_PS5_1;
    session.auto_regist = true;
    CHECK(!gamehub_apply_remote_registration(&session, &host) && keys_untouched(&session));
    session.auto_regist = false;
    CHECK(gamehub_apply_remote_registration(&session, &host));
    CHECK(memcmp(session.connect_info.morning, host.rp_key, sizeof(host.rp_key)) == 0);
    CHECK(memcmp(session.connect_info.regist_key, host.rp_regist_key, sizeof(host.rp_regist_key)) == 0);
    // Legacy standalone callers do not set the new constraint.
    ChiakiSession legacy = {0};
    CHECK(gamehub_apply_remote_registration(&legacy, &host));
    CHECK(memcmp(legacy.connect_info.morning, host.rp_key, sizeof(host.rp_key)) == 0);
    puts("Remote identity checks passed");
    return 0;
}
