// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include <chiaki/session.h>
#include <chiaki/videoreceiver.h>
#include <chiaki/fec.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const uint8_t h264_header[] = {
    0x00, 0x00, 0x00, 0x01, 0x67, 0x4d, 0x40, 0x32, 0x91, 0x8a, 0x01, 0xe0, 0x08, 0x9f, 0x97, 0x01,
		0x6a, 0x02, 0x02, 0x02, 0x80, 0x00, 0x03, 0xe9, 0x00, 0x01, 0xd4, 0xc0, 0x44, 0xd0, 0xf1, 0xf1,
		0x50, 0x00, 0x00, 0x00, 0x01, 0x68, 0xee, 0x3c, 0x80,
};

static const uint8_t h264_slice_i[] = {
    0x00, 0x00, 0x00, 0x01, 0x65, 0x88, 0x80, 0x82, 0x1f, 0x00, 0x49, 0xee, 0x03, 0x29, 0xff, 0xf8,
		0x7f, 0x88, 0x46, 0x44, 0x77, 0x17, 0xe7, 0x6d, 0xb3, 0xad, 0x38, 0x19, 0x74, 0x5a, 0xf1, 0x51,
};

static unsigned corrupt_requests;
static unsigned idr_requests;

// Test-only transport replacements.
ChiakiErrorCode gamehub_test_send_corrupt_frame(
    ChiakiStreamConnection *connection,
    ChiakiSeqNum16 start,
    ChiakiSeqNum16 end)
{
    (void)connection;
    (void)start;
    (void)end;

    corrupt_requests++;
    return CHIAKI_ERR_SUCCESS;
}

ChiakiErrorCode gamehub_test_send_idr_request(
    ChiakiStreamConnection *connection)
{
    (void)connection;

    idr_requests++;
    return CHIAKI_ERR_SUCCESS;
}

typedef struct
{
    ChiakiSession session;
    ChiakiVideoReceiver receiver;
    ChiakiLog log;

    unsigned headers_received;
    unsigned frames_received;
    bool unexpected_sample;
} ReceiverFixture;

static bool receive_sample(
    uint8_t *buf,
    size_t size,
    int32_t frames_lost,
    bool recovered,
    void *user)
{
    ReceiverFixture *fixture = user;
    (void)frames_lost;

    if (recovered)
        fixture->unexpected_sample = true;

    if (size == sizeof(h264_header) &&
        memcmp(buf, h264_header, size) == 0)
    {
        fixture->headers_received++;
        return true;
    }

    if (size == sizeof(h264_slice_i) &&
        memcmp(buf, h264_slice_i, size) == 0)
    {
        fixture->frames_received++;
        return true;
    }

    fixture->unexpected_sample = true;
    return false;
}

static ReceiverFixture *fixture_create(void)
{
    ReceiverFixture *fixture = calloc(1, sizeof(*fixture));

    if (!fixture)
        return NULL;

    ChiakiVideoProfile profile = {0};

    profile.width = 1920;
    profile.height = 1080;
    profile.header_sz = sizeof(h264_header);
    profile.header = malloc(sizeof(h264_header));

    if (!profile.header)
    {
        free(fixture);
        return NULL;
    }

    memcpy(profile.header, h264_header, sizeof(h264_header));

    chiaki_log_init(
        &fixture->log, 0, chiaki_log_cb_print, NULL);

    fixture->session.log = &fixture->log;

    fixture->session.connect_info.video_profile.codec =
        CHIAKI_CODEC_H264;

    chiaki_session_set_video_sample_cb(
        &fixture->session,
        receive_sample,
        fixture);

    chiaki_video_receiver_init(
        &fixture->receiver,
        &fixture->session,
        NULL);

    chiaki_video_receiver_stream_info(
        &fixture->receiver,
        &profile,
        1);

    return fixture;
}

static void fixture_destroy(ReceiverFixture *fixture)
{
    if (!fixture)
        return;

    chiaki_video_receiver_fini(&fixture->receiver);
    free(fixture);
}

static uint64_t missing_total(ReceiverFixture *fixture)
{
    return chiaki_video_receiver_get_sequence_missing_total(
        &fixture->receiver);
}

static bool reconstruction_stats_match(
    ReceiverFixture *fixture,
    uint64_t complete,
    uint64_t recovered,
    uint64_t fec_failed,
    uint64_t flush_failed)
{
    const GameHubVideoReconstructionStats stats =
        chiaki_video_receiver_get_reconstruction_stats(
            &fixture->receiver);

    return stats.complete_without_fec == complete &&
           stats.fec_recovered == recovered &&
           stats.fec_failed == fec_failed &&
           stats.flush_failed == flush_failed;
}

// Split each known H264 sample into two source units.
// One additional FEC unit is advertised but not needed.
static void send_unit(
    ReceiverFixture *fixture,
    uint16_t index,
    uint8_t profile,
    uint16_t unit)
{
    enum { UNIT_SIZE = sizeof(h264_slice_i) / 2 };

    uint8_t data[UNIT_SIZE + 2] = {0};

    memcpy(
        data + 2,
        h264_slice_i + unit * UNIT_SIZE,
        UNIT_SIZE);

    ChiakiTakionAVPacket packet = {0};

    packet.frame_index = index;
    packet.is_video = true;
    packet.unit_index = unit;
    packet.units_in_frame_total = 3;
    packet.units_in_frame_fec = 1;
    packet.adaptive_stream_index = profile;
    packet.data = data;
    packet.data_size = sizeof(data);

    chiaki_video_receiver_av_packet(
        &fixture->receiver, &packet);
}

static void send_frame(
    ReceiverFixture *fixture,
    uint16_t index,
    uint8_t profile)
{
    send_unit(fixture, index, profile, 0);
    send_unit(fixture, index, profile, 1);
}

static unsigned passed;
static unsigned total;

static void report(const char *name, bool ok)
{
    total++;

    if (ok)
        passed++;

    printf("%s: %s\n", ok ? "PASS" : "FAIL", name);
}

// Send a pre-encoded source or FEC unit to the real receiver.
static void send_encoded_unit(
    ReceiverFixture *fixture,
    uint16_t index,
    uint16_t unit,
    uint8_t *data,
    size_t size)
{
    ChiakiTakionAVPacket packet = {0};

    packet.frame_index = index;
    packet.is_video = true;
    packet.unit_index = unit;
    packet.units_in_frame_total = 3;
    packet.units_in_frame_fec = 1;
    packet.adaptive_stream_index = 0;
    packet.data = data;
    packet.data_size = size;

    chiaki_video_receiver_av_packet(
        &fixture->receiver, &packet);
}

// Recover a missing source unit using the real Chiaki FEC encoder.
static void run_fec_recovery(
    const char *name,
    uint16_t missing_unit,
    uint64_t initial_recovered)
{
    enum
    {
        SOURCE_COUNT = 2,
        FEC_COUNT = 1,
        PAYLOAD_SIZE = sizeof(h264_slice_i) / SOURCE_COUNT,
        SOURCE_SIZE = PAYLOAD_SIZE + 2,
        UNIT_SIZE = 32,
        PADDING_SIZE = UNIT_SIZE - SOURCE_SIZE
    };

    _Static_assert(
        sizeof(h264_slice_i) % SOURCE_COUNT == 0,
        "H264 sample must split into equal source units");

    _Static_assert(
        SOURCE_SIZE <= UNIT_SIZE,
        "Source unit exceeds FEC block size");

    ReceiverFixture *fixture = fixture_create();

    uint8_t *encoded = calloc(
        SOURCE_COUNT + FEC_COUNT,
        UNIT_SIZE);

    bool ok = fixture != NULL &&
              encoded != NULL &&
              missing_unit < SOURCE_COUNT;

    if (ok)
    {
        // Prepare padded source units with the big-endian
        // padding length required by FrameProcessor.
        for (size_t i = 0; i < SOURCE_COUNT; i++)
        {
            uint8_t *unit = encoded + i * UNIT_SIZE;

            unit[0] = (uint8_t)(PADDING_SIZE >> 8);
            unit[1] = (uint8_t)(PADDING_SIZE & 0xff);

            memcpy(
                unit + 2,
                h264_slice_i + i * PAYLOAD_SIZE,
                PAYLOAD_SIZE);
        }

        // Equal unit size and stride ensure correct parity placement.
        ChiakiErrorCode err = chiaki_fec_encode(
            encoded,
            UNIT_SIZE,
            UNIT_SIZE,
            SOURCE_COUNT,
            FEC_COUNT);

        ok = err == CHIAKI_ERR_SUCCESS;
    }

    if (ok)
    {
        corrupt_requests = 0;
        idr_requests = 0;

        uint16_t received_unit =
            missing_unit == 0 ? 1 : 0;

        fixture->receiver.reconstruction_stats.fec_recovered =
            initial_recovered;

        const uint64_t expected_recovered =
            initial_recovered == UINT64_MAX
                ? UINT64_MAX
                : initial_recovered + 1;

        ok = reconstruction_stats_match(
            fixture, 0, initial_recovered, 0, 0);

        // Only one source unit arrives.
        send_encoded_unit(
            fixture,
            1,
            received_unit,
            encoded + received_unit * UNIT_SIZE,
            SOURCE_SIZE);

        ok = reconstruction_stats_match(
                 fixture, 0, initial_recovered, 0, 0) &&
             fixture->frames_received == 0 &&
             ok;

        // The FEC unit must allow recovery of the missing source.
        send_encoded_unit(
            fixture,
            1,
            SOURCE_COUNT,
            encoded + SOURCE_COUNT * UNIT_SIZE,
            UNIT_SIZE);

        ok = reconstruction_stats_match(
                 fixture, 0, expected_recovered, 0, 0) &&
             fixture->frames_received == 1 &&
             fixture->headers_received == 1 &&
             missing_total(fixture) == 0 &&
             !fixture->unexpected_sample &&
             corrupt_requests == 0 &&
             idr_requests == 0 &&
             ok;

        // A subsequent complete frame must increment only
        // the non-FEC reconstruction counter.
        send_frame(fixture, 2, 0);

        ok = reconstruction_stats_match(
                 fixture, 1, expected_recovered, 0, 0) &&
             fixture->frames_received == 2 &&
             missing_total(fixture) == 0 &&
             !fixture->unexpected_sample &&
             ok;
    }

    free(encoded);
    fixture_destroy(fixture);

    report(name, ok);
}

typedef struct
{
    uint16_t index;
    uint8_t profile;
    uint64_t expected_missing;
    unsigned expected_frames;
} SequenceStep;

static void run_sequence(
    const char *name,
    const SequenceStep *steps,
    size_t length,
    bool require_corrupt_request)
{
    ReceiverFixture *fixture = fixture_create();

    if (!fixture)
    {
        report(name, false);
        return;
    }

    corrupt_requests = 0;
    idr_requests = 0;

    bool ok = missing_total(fixture) == 0;

    for (size_t i = 0; i < length; i++)
    {
        send_frame(
            fixture,
            steps[i].index,
            steps[i].profile);

        if (missing_total(fixture) !=
                steps[i].expected_missing ||
            fixture->frames_received !=
                steps[i].expected_frames)
        {
            printf("Unexpected result at index %u\n",
                   (unsigned)steps[i].index);
            ok = false;
        }
    }

    ok = ok &&
         fixture->headers_received == 1 &&
         !fixture->unexpected_sample &&
         idr_requests == 0 &&
         (!require_corrupt_request || corrupt_requests > 0);

    fixture_destroy(fixture);
    report(name, ok);
}

#define RUN_SEQUENCE(name, steps, corrupt) \
    run_sequence(name, steps, \
        sizeof(steps) / sizeof((steps)[0]), corrupt)

int main(void)
{
    const SequenceStep continuous[] = {
        {1, 0, 0, 1},
        {2, 0, 0, 2},
        {3, 0, 0, 3},
    };

    const SequenceStep gaps[] = {
        {1, 0, 0, 1},
        {4, 0, 2, 2},
        {5, 0, 2, 3},
        {8, 0, 4, 4},
    };

    const SequenceStep duplicate_and_old[] = {
        {1, 0, 0, 1},
        {4, 0, 2, 2},
        {4, 0, 2, 2},
        {2, 0, 2, 2},
        {5, 0, 2, 3},
    };

    const SequenceStep invalid_profile[] = {
        {1, 0, 0, 1},
        {8, 1, 0, 1},
        {2, 0, 0, 2},
    };

    const SequenceStep wrap[] = {
        {65534, 0, 0, 1},
        {65535, 0, 0, 2},
        {0, 0, 0, 3},
        {1, 0, 0, 4},
    };

    const SequenceStep wrap_losses[] = {
        {65534, 0, 0, 1},
        {1, 0, 2, 2},
        {65535, 0, 2, 2},
        {2, 0, 2, 3},
    };

    const SequenceStep arbitrary_start[] = {
        {40000, 0, 0, 1},
        {40001, 0, 0, 2},
    };

    RUN_SEQUENCE("continuous frames", continuous, false);
    RUN_SEQUENCE("independent sequence gaps", gaps, true);
    RUN_SEQUENCE("duplicate and older frames",
                 duplicate_and_old, true);
    RUN_SEQUENCE("invalid profile ignored",
                 invalid_profile, false);
    RUN_SEQUENCE("normal sequence wrap", wrap, false);
    RUN_SEQUENCE("sequence wrap with losses",
                 wrap_losses, true);
    RUN_SEQUENCE("arbitrary initial index",
                 arbitrary_start, false);

    // Check repeated packets within an incomplete frame.
    {
        ReceiverFixture *fixture = fixture_create();
        bool ok = fixture != NULL;

        if (fixture)
        {
            send_unit(fixture, 1, 0, 0);

            ok = ok &&
                 missing_total(fixture) == 0 &&
                 fixture->frames_received == 0;

            send_unit(fixture, 1, 0, 0);

            ok = ok &&
                 missing_total(fixture) == 0 &&
                 fixture->frames_received == 0;

            send_unit(fixture, 1, 0, 1);

            ok = ok &&
                 missing_total(fixture) == 0 &&
                 fixture->frames_received == 1 &&
                 !fixture->unexpected_sample;

            fixture_destroy(fixture);
        }

        report("multiple units and duplicate packet", ok);
    }

    // Check independent receivers and a newly created session.
    {
        ReceiverFixture *first = fixture_create();
        ReceiverFixture *second = fixture_create();

        bool ok = first && second;

        if (ok)
        {
            send_frame(first, 1, 0);
            send_frame(first, 5, 0);

            send_frame(second, 1, 0);
            send_frame(second, 3, 0);

            ok = missing_total(first) == 3 &&
                 missing_total(second) == 1;

            fixture_destroy(first);
            first = fixture_create();

            ok = ok &&
                 first &&
                 missing_total(first) == 0 &&
                 missing_total(second) == 1;

            if (first)
            {
                send_frame(first, 40000, 0);

                ok = ok &&
                     missing_total(first) == 0 &&
                     missing_total(second) == 1 &&
                     first->frames_received == 1 &&
                     second->frames_received == 2 &&
                     !first->unexpected_sample &&
                     !second->unexpected_sample;
            }
        }

        fixture_destroy(first);
        fixture_destroy(second);

        report("receiver isolation and new session", ok);
    }

    // Verify successful reconstruction without FEC correction.
    {
        ReceiverFixture *fixture = fixture_create();
        bool ok = fixture != NULL;

        if (fixture)
        {
            // All counters must start at zero.
            ok = reconstruction_stats_match(
                fixture, 0, 0, 0, 0) && ok;

            // An incomplete frame must not count as reconstructed.
            send_unit(fixture, 1, 0, 0);

            ok = reconstruction_stats_match(
                fixture, 0, 0, 0, 0) && ok;

            // Duplicate packets must not affect reconstruction stats.
            send_unit(fixture, 1, 0, 0);

            ok = reconstruction_stats_match(
                fixture, 0, 0, 0, 0) && ok;

            // Completing the frame must increment exactly one counter.
            send_unit(fixture, 1, 0, 1);

            ok = reconstruction_stats_match(
                fixture, 1, 0, 0, 0) && ok;

            // Reconstruction counters must accumulate across frames.
            send_frame(fixture, 2, 0);

            ok = reconstruction_stats_match(
                fixture, 2, 0, 0, 0) && ok;

            ok = ok &&
                 fixture->frames_received == 2 &&
                 fixture->headers_received == 1 &&
                 missing_total(fixture) == 0 &&
                 !fixture->unexpected_sample;

            fixture_destroy(fixture);
        }

        report("reconstruction without FEC", ok);
    }

    run_fec_recovery(
        "FEC recovery of second source unit", 1, 0);

    run_fec_recovery(
        "FEC recovery of first source unit", 0, 0);

    // Verify consecutive failures with insufficient FEC data.
    {
        ReceiverFixture *fixture = fixture_create();
        bool ok = fixture != NULL;

        if (fixture)
        {
            corrupt_requests = 0;
            idr_requests = 0;

            fixture->session.connect_info.enable_idr_on_fec_failure =
                false;

            // Frame 1: receive only one of two source units.
            // Neither the second source nor the FEC unit arrives.
            send_unit(fixture, 1, 0, 0);

            ok = reconstruction_stats_match(
                fixture, 0, 0, 0, 0) && ok;

            // Frame 2 forces reconstruction of incomplete frame 1.
            send_unit(fixture, 2, 0, 0);

            ok = reconstruction_stats_match(
                     fixture, 0, 0, 1, 0) &&
                 fixture->frames_received == 0 &&
                 missing_total(fixture) == 0 &&
                 ok;

            // Frame 3 forces reconstruction of incomplete frame 2.
            send_unit(fixture, 3, 0, 0);

            ok = reconstruction_stats_match(
                     fixture, 0, 0, 2, 0) &&
                 fixture->frames_received == 0 &&
                 missing_total(fixture) == 0 &&
                 ok;

            // Complete frame 3 to verify normal recovery.
            send_unit(fixture, 3, 0, 1);

            ok = reconstruction_stats_match(
                     fixture, 1, 0, 2, 0) &&
                 fixture->frames_received == 1 &&
                 fixture->headers_received == 1 &&
                 missing_total(fixture) == 0 &&
                 corrupt_requests > 0 &&
                 idr_requests == 0 &&
                 !fixture->unexpected_sample &&
                 ok;

            fixture_destroy(fixture);
        }

        report("consecutive FEC failures", ok);
    }

    // Verify generic failure when no source units are expected.
    {
        ReceiverFixture *fixture = fixture_create();
        bool ok = fixture != NULL;

        if (fixture)
        {
            corrupt_requests = 0;
            idr_requests = 0;

            uint8_t data[32] = {0};

            ChiakiTakionAVPacket packet = {0};

            packet.frame_index = 1;
            packet.is_video = true;
            packet.unit_index = 0;
            packet.units_in_frame_total = 1;
            packet.units_in_frame_fec = 1;
            packet.adaptive_stream_index = 0;
            packet.data = data;
            packet.data_size = sizeof(data);

            // Zero source units cause a generic flush failure.
            chiaki_video_receiver_av_packet(
                &fixture->receiver, &packet);

            ok = reconstruction_stats_match(
                     fixture, 0, 0, 0, 1) &&
                 fixture->frames_received == 0 &&
                 missing_total(fixture) == 0 &&
                 corrupt_requests == 0 &&
                 idr_requests == 0 &&
                 ok;

            // The same malformed frame causes another attempt.
            chiaki_video_receiver_av_packet(
                &fixture->receiver, &packet);

            ok = reconstruction_stats_match(
                     fixture, 0, 0, 0, 2) &&
                 fixture->frames_received == 0 &&
                 ok;

            // Moving to frame 2 retries the previous flush once.
            send_frame(fixture, 2, 0);

            ok = reconstruction_stats_match(
                     fixture, 1, 0, 0, 3) &&
                 fixture->frames_received == 1 &&
                 fixture->headers_received == 1 &&
                 missing_total(fixture) == 0 &&
                 idr_requests == 0 &&
                 !fixture->unexpected_sample &&
                 ok;

            fixture_destroy(fixture);
        }

        report("generic reconstruction failure", ok);
    }

    // Verify independent reconstruction statistics per receiver.
    {
        ReceiverFixture *first = fixture_create();
        ReceiverFixture *second = fixture_create();

        bool ok = first && second;

        if (ok)
        {
            second->session.connect_info.enable_idr_on_fec_failure =
                false;

            send_frame(first, 1, 0);
            send_frame(first, 2, 0);

            send_unit(second, 1, 0, 0);
            send_frame(second, 2, 0);

            ok = reconstruction_stats_match(
                     first, 2, 0, 0, 0) &&
                 reconstruction_stats_match(
                     second, 1, 0, 1, 0);

            fixture_destroy(first);
            first = fixture_create();

            ok = ok &&
                 first &&
                 reconstruction_stats_match(
                     first, 0, 0, 0, 0) &&
                 reconstruction_stats_match(
                     second, 1, 0, 1, 0);

            if (first)
            {
                send_frame(first, 100, 0);

                ok = reconstruction_stats_match(
                         first, 1, 0, 0, 0) &&
                     reconstruction_stats_match(
                         second, 1, 0, 1, 0) &&
                     ok;
            }
        }

        fixture_destroy(first);
        fixture_destroy(second);

        report("reconstruction session isolation", ok);
    }

    // Verify saturation through actual reconstruction attempts.
    {
        ReceiverFixture *fixture = fixture_create();
        bool ok = fixture != NULL;

        if (fixture)
        {
            fixture->session.connect_info.enable_idr_on_fec_failure =
                false;

            const uint64_t max = UINT64_MAX;

            // Seed counters near their limit in this
            // single-threaded test fixture only.
            fixture->receiver.reconstruction_stats.complete_without_fec =
                max - 1;

            fixture->receiver.reconstruction_stats.fec_failed =
                max - 1;

            fixture->receiver.reconstruction_stats.flush_failed =
                max - 1;

            uint8_t data[32] = {0};

            ChiakiTakionAVPacket packet = {0};

            packet.frame_index = 1;
            packet.is_video = true;
            packet.unit_index = 0;
            packet.units_in_frame_total = 1;
            packet.units_in_frame_fec = 1;
            packet.adaptive_stream_index = 0;
            packet.data = data;
            packet.data_size = sizeof(data);

            // Reach and exceed the generic failure counter limit.
            chiaki_video_receiver_av_packet(
                &fixture->receiver, &packet);

            ok = reconstruction_stats_match(
                     fixture, max - 1, 0, max - 1, max) &&
                 ok;

            chiaki_video_receiver_av_packet(
                &fixture->receiver, &packet);

            ok = reconstruction_stats_match(
                     fixture, max - 1, 0, max - 1, max) &&
                 ok;

            // Reach and exceed the FEC failure counter limit.
            send_unit(fixture, 2, 0, 0);
            send_unit(fixture, 3, 0, 0);

            ok = reconstruction_stats_match(
                     fixture, max - 1, 0, max, max) &&
                 ok;

            send_unit(fixture, 4, 0, 0);

            ok = reconstruction_stats_match(
                     fixture, max - 1, 0, max, max) &&
                 ok;

            // Reach and exceed the complete frame counter limit.
            send_unit(fixture, 4, 0, 1);

            ok = reconstruction_stats_match(
                     fixture, max, 0, max, max) &&
                 ok;

            send_frame(fixture, 5, 0);

            ok = reconstruction_stats_match(
                     fixture, max, 0, max, max) &&
                 fixture->frames_received == 2 &&
                 missing_total(fixture) == 0 &&
                 !fixture->unexpected_sample &&
                 ok;

            fixture_destroy(fixture);
        }

        report("reconstruction counter saturation", ok);
    }

    // Verify that a real successful FEC reconstruction
    // cannot overflow an already saturated counter.
    run_fec_recovery(
        "FEC recovery counter saturation",
        1,
        UINT64_MAX);

    printf("%u/%u integration scenarios passed\n",
           passed, total);

    return passed == total ? EXIT_SUCCESS : EXIT_FAILURE;
}
