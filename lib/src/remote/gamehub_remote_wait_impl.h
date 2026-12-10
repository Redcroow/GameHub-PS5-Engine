// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
#pragma once

// Private implementation shared by holepunch.c and deterministic test doubles.
// Include after the Session/Notification definitions and helper declarations.

static ChiakiErrorCode wait_for_notification(
    Session *session, Notification** out,
    uint16_t types, uint64_t timeout_ms)
{
    const uint64_t deadline = chiaki_time_now_monotonic_ms() + timeout_ms;
    Notification *last_known = NULL;
    ChiakiErrorCode err = CHIAKI_ERR_SUCCESS;
    *out = NULL;
    chiaki_mutex_lock(&session->notif_mutex);
    while(true)
    {
        if(take_main_cancel(session))
        {
            err = CHIAKI_ERR_CANCELED;
            break;
        }
        const uint64_t remaining = gamehub_remote_remaining_ms(deadline, chiaki_time_now_monotonic_ms());
        if(!remaining)
        {
            err = CHIAKI_ERR_TIMEOUT;
            break;
        }
        Notification *notif = last_known ? last_known->next : session->ws_notification_queue->front;
        while(notif)
        {
            if(notif->type & types)
            {
                *out = notif;
                err = CHIAKI_ERR_SUCCESS;
                goto cleanup;
            }
            last_known = notif;
            notif = notif->next;
        }
        // Signals are hints; recheck cancellation and deadline even if a
        // signal was missed, or unrelated notifications keep arriving.
        err = chiaki_cond_timedwait(&session->notif_cond, &session->notif_mutex,
            remaining < 100 ? remaining : 100);
        if(err != CHIAKI_ERR_SUCCESS && err != CHIAKI_ERR_TIMEOUT)
            break;
    }
cleanup:
    chiaki_mutex_unlock(&session->notif_mutex);
    return err;
}

static ChiakiErrorCode wait_for_session_message(
    Session *session, SessionMessage** out,
    uint16_t types, uint64_t timeout_ms)
{
    const uint64_t deadline = chiaki_time_now_monotonic_ms() + timeout_ms;
    *out = NULL;
    for(;;)
    {
        Notification *notif = NULL;
        const uint64_t remaining = gamehub_remote_remaining_ms(deadline, chiaki_time_now_monotonic_ms());
        if(!remaining)
            return CHIAKI_ERR_TIMEOUT;
        ChiakiErrorCode err = wait_for_notification(session, &notif,
            NOTIFICATION_TYPE_SESSION_MESSAGE_CREATED, remaining);
        if(err != CHIAKI_ERR_SUCCESS)
            return err;
        if(take_main_cancel(session))
        {
            clear_notification(session, notif);
            return CHIAKI_ERR_CANCELED;
        }

        SessionMessage *msg = NULL;
        json_object *payload = session_message_get_payload(session->log, notif->json);
        err = payload ? session_message_parse(session->log, payload, &msg) : CHIAKI_ERR_INVALID_DATA;
        json_object_put(payload);
        // The parsed message owns its fields. Consume every notification
        // once, including successful ACKs and invalid messages.
        clear_notification(session, notif);
        if(err != CHIAKI_ERR_SUCCESS || !msg)
        {
            session_message_free(msg);
            return err == CHIAKI_ERR_SUCCESS ? CHIAKI_ERR_INVALID_DATA : err;
        }
        if(msg->action & SESSION_MESSAGE_ACTION_TERMINATE)
        {
            session_message_free(msg);
            return CHIAKI_ERR_CANCELED;
        }
        if(!(msg->action & types))
        {
            session_message_free(msg);
            continue;
        }
        *out = msg;
        return CHIAKI_ERR_SUCCESS;
    }
}

/**
 * Wait for an ack for a SessionMessage
 *
 * @param[in] session Pointer to the session context
 * @param[in] req_id The request id of the message to be acked (will also be the request id of the ack)
 * @param[in] timeout_ms The amount of time to wait before timing out
*/

static ChiakiErrorCode wait_for_session_message_ack(
    Session *session, int req_id, uint64_t timeout_ms)
{
    const uint64_t deadline = chiaki_time_now_monotonic_ms() + timeout_ms;
    for(;;)
    {
        const uint64_t remaining = gamehub_remote_remaining_ms(deadline, chiaki_time_now_monotonic_ms());
        if(!remaining)
            return CHIAKI_ERR_TIMEOUT;
        SessionMessage *msg = NULL;
        ChiakiErrorCode err = wait_for_session_message(session, &msg,
            SESSION_MESSAGE_ACTION_RESULT, remaining);
        if(err != CHIAKI_ERR_SUCCESS)
            return err;
        const bool canceled = take_main_cancel(session);
        const bool matches = msg->req_id == req_id;
        const bool accepted = msg->error == 0;
        session_message_free(msg);
        if(canceled)
            return CHIAKI_ERR_CANCELED;
        if(!matches)
            continue;
        return accepted ? CHIAKI_ERR_SUCCESS : CHIAKI_ERR_INVALID_DATA;
    }
}
