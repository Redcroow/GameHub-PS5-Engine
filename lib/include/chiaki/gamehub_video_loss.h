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

#endif // GAMEHUB_VIDEO_LOSS_H
