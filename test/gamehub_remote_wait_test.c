// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
// Deterministic test doubles for the actual private wait implementation.
// No PSN credentials, network calls, wall-clock sleeps or real threads.
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include "../lib/src/remote/gamehub_remote_wait.h"

typedef enum {
    CHIAKI_ERR_SUCCESS, CHIAKI_ERR_TIMEOUT, CHIAKI_ERR_CANCELED,
    CHIAKI_ERR_INVALID_DATA, CHIAKI_ERR_UNKNOWN
} ChiakiErrorCode;

enum {
    NOTIFICATION_TYPE_SESSION_MESSAGE_CREATED = 1,
    SESSION_MESSAGE_ACTION_RESULT = 2,
    SESSION_MESSAGE_ACTION_OFFER = 4,
    SESSION_MESSAGE_ACTION_TERMINATE = 8
};

typedef struct {
    int action, req_id, error;
    bool invalid;
} json_object;
typedef struct Notification {
    struct Notification *next;
    int type;
    json_object *json;
} Notification;
typedef struct {
    Notification *front;
} NotificationQueue;
typedef struct {
    int action, req_id, error;
} SessionMessage;
typedef struct {
    NotificationQueue *ws_notification_queue;
    int notif_mutex, notif_cond, log;
    bool canceled;
} Session;

static uint64_t fake_now;
static unsigned waits, consumed, live_messages;
static bool cancel_on_wait;
static bool wake_spuriously;
static bool append_on_wait;
static NotificationQueue queue;
static Notification delayed;
static json_object delayed_json;

#define CHECK(x) do { if(!(x)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while(0)
static uint64_t chiaki_time_now_monotonic_ms(void) { return fake_now; }
static void chiaki_mutex_lock(int *m) { if((*m)++) abort(); }
static void chiaki_mutex_unlock(int *m) { if(--(*m)) abort(); }
static bool take_main_cancel(Session *s) {
    const bool result = s->canceled;
    s->canceled = false;
    return result;
}
static Session *active;
static ChiakiErrorCode chiaki_cond_timedwait(int *cond, int *mutex, uint64_t ms) {
    (void)cond;
    if(*mutex != 1 || !ms || ms > 100) abort();
    ++waits;
    fake_now += ms;
    if(cancel_on_wait) active->canceled = true;
    if(append_on_wait) {
        Notification **tail = &queue.front;
        while(*tail) tail = &(*tail)->next;
        *tail = &delayed;
        append_on_wait = false;
    }
    return wake_spuriously ? CHIAKI_ERR_SUCCESS : CHIAKI_ERR_TIMEOUT;
}
static void clear_notification(Session *s, Notification *n) {
    if(s->notif_mutex != 0) abort();
    Notification **link = &s->ws_notification_queue->front;
    while(*link && *link != n) link = &(*link)->next;
    if(!*link) abort();
    *link = n->next;
    ++consumed;
}
static json_object *session_message_get_payload(int log, json_object *json) {
    (void)log;
    return json;
}
static void json_object_put(json_object *json) { (void)json; }
static ChiakiErrorCode session_message_parse(int log, json_object *j, SessionMessage **out) {
    (void)log;
    if(j->invalid) return CHIAKI_ERR_INVALID_DATA;
    *out = malloc(sizeof(**out));
    if(!*out) abort();
    **out = (SessionMessage){j->action, j->req_id, j->error};
    ++live_messages;
    return CHIAKI_ERR_SUCCESS;
}
static void session_message_free(SessionMessage *m) {
    if(m) { --live_messages; free(m); }
}

#include "../lib/src/remote/gamehub_remote_wait_impl.h"

static void reset(Session *s, Notification *head) {
    queue.front = head;
    *s = (Session){.ws_notification_queue = &queue};
    active = s;
    fake_now = 1000;
    waits = consumed = live_messages = 0;
    cancel_on_wait = wake_spuriously = append_on_wait = false;
}
static Notification event(json_object *j, Notification *next) {
    return (Notification){.next=next, .type=NOTIFICATION_TYPE_SESSION_MESSAGE_CREATED, .json=j};
}

int main(void) {
    Session s;
    SessionMessage *msg = NULL;
    Notification *found = NULL;
    json_object good = {SESSION_MESSAGE_ACTION_RESULT, 42, 0, false};
    json_object wrong = {SESSION_MESSAGE_ACTION_RESULT, 41, 0, false};
    json_object rejected = {SESSION_MESSAGE_ACTION_RESULT, 42, 1, false};
    json_object offer = {SESSION_MESSAGE_ACTION_OFFER, 42, 0, false};
    json_object terminate = {SESSION_MESSAGE_ACTION_TERMINATE, 0, 0, false};
    json_object invalid = {.invalid=true};
    Notification a = event(&good, NULL);
    Notification b = event(&wrong, &a);
    // 1. Cancellation takes priority even when a matching item is queued.
    reset(&s, &a);
    s.canceled = true;
    CHECK(wait_for_notification(&s, &found, 1, 1000) == CHIAKI_ERR_CANCELED);
    CHECK(found == NULL && waits == 0 && s.notif_mutex == 0);
    // 2. A missed signal/spurious wake does not renew the timeout.
    reset(&s, NULL);
    wake_spuriously = true;
    CHECK(wait_for_notification(&s, &found, 1, 250) == CHIAKI_ERR_TIMEOUT);
    CHECK(fake_now == 1250 && waits == 3 && s.notif_mutex == 0);
    // 3. Cancellation during a wait returns on the next poll.
    reset(&s, NULL);
    cancel_on_wait = true;
    CHECK(wait_for_notification(&s, &found, 1, 5000) == CHIAKI_ERR_CANCELED);
    CHECK(waits == 1 && fake_now == 1100 && s.notif_mutex == 0);
    // 4. A matching notification appended behind unrelated ones is found.
    Notification unrelated = {.type=16};
    reset(&s, &unrelated);
    delayed_json = good;
    delayed = event(&delayed_json, NULL);
    append_on_wait = true;
    CHECK(wait_for_notification(&s, &found, 1, 500) == CHIAKI_ERR_SUCCESS);
    CHECK(found == &delayed && waits == 1 && s.notif_mutex == 0);
    // 5. Wrong ACK is consumed exactly once, correct ACK accepted.
    reset(&s, &b);
    CHECK(wait_for_session_message_ack(&s, 42, 500) == CHIAKI_ERR_SUCCESS);
    CHECK(consumed == 2 && queue.front == NULL && live_messages == 0);
    // 6. Rejected ACK is not reported as success.
    a = event(&rejected, NULL);
    reset(&s, &a);
    CHECK(wait_for_session_message_ack(&s, 42, 500) == CHIAKI_ERR_INVALID_DATA);
    CHECK(consumed == 1 && live_messages == 0);
    // 7. A wrong ACK without a replacement times out, rather than looping.
    a = event(&wrong, NULL);
    reset(&s, &a);
    CHECK(wait_for_session_message_ack(&s, 42, 250) == CHIAKI_ERR_TIMEOUT);
    CHECK(consumed == 1 && fake_now == 1250 && live_messages == 0);
    // 8. Ignore an unrelated action and consume successful message.
    a = event(&good, NULL);
    b = event(&offer, &a);
    reset(&s, &b);
    CHECK(wait_for_session_message(&s, &msg, SESSION_MESSAGE_ACTION_RESULT, 500) == CHIAKI_ERR_SUCCESS);
    CHECK(msg && msg->req_id == 42 && consumed == 2 && queue.front == NULL);
    session_message_free(msg);
    CHECK(live_messages == 0);
    // 9. TERMINATE aborts.
    a = event(&terminate, NULL);
    reset(&s, &a);
    CHECK(wait_for_session_message(&s, &msg, SESSION_MESSAGE_ACTION_RESULT, 500) == CHIAKI_ERR_CANCELED);
    CHECK(msg == NULL && consumed == 1 && live_messages == 0);
    // 10. Invalid payload is consumed, fails closed.
    a = event(&invalid, NULL);
    reset(&s, &a);
    CHECK(wait_for_session_message(&s, &msg, SESSION_MESSAGE_ACTION_RESULT, 500) == CHIAKI_ERR_INVALID_DATA);
    CHECK(msg == NULL && consumed == 1 && live_messages == 0);
    // 11. Deadline arithmetic clamps at zero.
    CHECK(gamehub_remote_remaining_ms(1000, 999) == 1);
    CHECK(gamehub_remote_remaining_ms(1000, 1000) == 0);
    CHECK(gamehub_remote_remaining_ms(1000, 1001) == 0);
    // 12. Strict hex (a malformed suffix cannot partly overwrite identity).
    uint8_t bytes[2] = {0x55,0x55};
    CHECK(!gamehub_remote_decode_hex("0a1z", bytes, 2));
    CHECK(!gamehub_remote_decode_hex("0a 1", bytes, 2));
    CHECK(!gamehub_remote_decode_hex("0a1", bytes, 2));
    CHECK(!gamehub_remote_decode_hex("0a1b00", bytes, 2));
    CHECK(bytes[0] == 0x55 && bytes[1] == 0x55);
    CHECK(gamehub_remote_decode_hex("aF09", bytes, 2));
    CHECK(bytes[0] == 0xaf && bytes[1] == 9);
    puts("12 remote negotiation scenarios passed");
    return 0;
}
