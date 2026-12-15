// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#ifndef GAMEHUB_VIDEO_LOSS_H
#define GAMEHUB_VIDEO_LOSS_H

#include <stdint.h>
#include <stdbool.h>

// Independent sequence tracking state for each video receiver.
typedef struct gamehub_video_sequence_tracker_t
{
    bool initialized;
    uint16_t last_observed;
    uint64_t missing_total;
} GameHubVideoSequenceTracker;


// Cumulative reconstruction outcomes for one video receiver.
// These counters describe flush results, not displayed frames.
typedef struct gamehub_video_reconstruction_stats_t
{
    uint64_t complete_without_fec;
    uint64_t fec_recovered;
    uint64_t fec_failed;
    uint64_t flush_failed;
} GameHubVideoReconstructionStats;

#endif // GAMEHUB_VIDEO_LOSS_H
