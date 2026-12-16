// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
#ifndef GAMEHUB_NATIVE_VIDEO_SNAPSHOT_H
#define GAMEHUB_NATIVE_VIDEO_SNAPSHOT_H
#include <chiaki/streamconnection.h>

// The caller owns state_mutex and thereby protects the receiver lifetime.
// Never hold both receiver mutexes simultaneously. Independent groups are
// sampled at nearby instants, not as one atomic pipeline transaction.
static inline bool gamehub_collect_video_snapshot(
        ChiakiVideoReceiver *receiver, GameHubVideoReceiverSnapshot *out,
        bool try_only)
{
    GameHubVideoReceiverSnapshot value = {0};
    if(!receiver || !out)
        return false;
    ChiakiErrorCode err = try_only
        ? chiaki_mutex_trylock(&receiver->frames_lost_mutex)
        : chiaki_mutex_lock(&receiver->frames_lost_mutex);
    if(err != CHIAKI_ERR_SUCCESS)
        return false;
    value.legacy_frames_lost = receiver->frames_lost_total;
    value.sequence_missing_total = receiver->sequence_tracker.missing_total;
    value.reconstruction = receiver->reconstruction_stats;
    value.reference = receiver->reference_stats;
    chiaki_mutex_unlock(&receiver->frames_lost_mutex);

    err = try_only
        ? chiaki_mutex_trylock(&receiver->waiting_for_idr_mutex)
        : chiaki_mutex_lock(&receiver->waiting_for_idr_mutex);
    if(err != CHIAKI_ERR_SUCCESS)
        return false;
    value.idr = receiver->idr_stats;
    value.waiting_for_idr = receiver->waiting_for_idr;
    chiaki_mutex_unlock(&receiver->waiting_for_idr_mutex);
    *out = value;
    return true;
}

// Called after transport shutdown, immediately before receiver destruction.
// No raw receiver pointer escapes this operation.
static inline void gamehub_store_final_video_locked(ChiakiStreamConnection *connection)
{
    connection->telemetry_final_video_available = gamehub_collect_video_snapshot(
        connection->video_receiver, &connection->telemetry_final_video, false);
}
#endif
