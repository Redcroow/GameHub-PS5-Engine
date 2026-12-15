// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include <chiaki/session.h>
#include <chiaki/videoreceiver.h>
#include <chiaki/fec.h>
#include <chiaki/bitstream.h>
#include <chiaki/time.h>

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

static const uint8_t h264_slice_p[] = {
    0x00, 0x00, 0x00, 0x01, 0x41, 0x9a, 0x04, 0x44, 0x3f, 0x41, 0x5b, 0xf4, 0x65, 0xb4, 0x3e, 0x1a,
		0xd3, 0xa0, 0x28, 0x1f, 0x83, 0x63, 0x0e, 0xc2, 0xfc, 0x9d, 0x7a, 0xc7, 0xc4, 0x7d, 0xf9, 0x18,
};

static const uint8_t h265_header[] = {
    0x00, 0x00, 0x00, 0x01, 0x40, 0x01, 0x0c, 0x01, 0xff, 0xff, 0x01, 0x60, 0x00, 0x00, 0x03, 0x00,
		0xb0, 0x00, 0x00, 0x03, 0x00, 0x00, 0x03, 0x00, 0x96, 0x0a, 0xc0, 0x90, 0x00, 0x00, 0x00, 0x01,
		0x42, 0x01, 0x01, 0x01, 0x60, 0x00, 0x00, 0x03, 0x00, 0xb0, 0x00, 0x00, 0x03, 0x00, 0x00, 0x03,
		0x00, 0x96, 0xa0, 0x03, 0xc0, 0x80, 0x11, 0x07, 0xcb, 0xc2, 0xb9, 0x24, 0x29, 0x52, 0x70, 0x16,
		0xa0, 0x20, 0x20, 0x20, 0x80, 0x00, 0x07, 0xd2, 0x00, 0x01, 0xd4, 0xc0, 0x20, 0xe5, 0xa1, 0xe3,
		0xd0, 0x00, 0x00, 0x00, 0x01, 0x44, 0x01, 0xc0, 0xf3, 0xc0, 0x4c, 0x90,
};

static const uint8_t h265_slice_i[] = {
    0x00, 0x00, 0x00, 0x01, 0x28, 0x01, 0xac, 0x25, 0xcf, 0x83, 0xff, 0x23, 0x54, 0xab, 0x5c, 0xf5,
		0x7a, 0x06, 0x7c, 0x3f, 0x31, 0x9b, 0xe6, 0x10, 0x57, 0xe8, 0x0e, 0xcf, 0xdd, 0xda, 0xdb, 0x3f,
};

static const uint8_t h265_slice_p[] = {
    0x00, 0x00, 0x00, 0x01, 0x02, 0x01, 0xd2, 0x85, 0x7a, 0xaa, 0xa6, 0x08, 0x60, 0x13, 0x55, 0x17,
		0x6b, 0x71, 0x72, 0xf9, 0x6e, 0xd4, 0xf2, 0x66, 0x78, 0x0c, 0x12, 0xe7, 0x79, 0xf0, 0xbc, 0xc9,
};

static unsigned corrupt_requests;
static unsigned idr_requests;
static ChiakiErrorCode idr_send_result = CHIAKI_ERR_SUCCESS;

// Test-only clock. No wall-clock delays are required.
static uint64_t test_now_ms = 10000;

uint64_t gamehub_test_time_now_monotonic_us(void)
{
    return test_now_ms * UINT64_C(1000);
}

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
    return idr_send_result;
}

typedef struct
{
    ChiakiSession session;
    ChiakiVideoReceiver receiver;
    ChiakiLog log;

    unsigned headers_received;
    unsigned frames_received;
    unsigned recovered_frames;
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

static bool receive_h265_sample(
    uint8_t *buf,
    size_t size,
    int32_t frames_lost,
    bool recovered,
    void *user)
{
    ReceiverFixture *fixture = user;
    (void)frames_lost;

    if (!recovered &&
        size == sizeof(h265_header) &&
        memcmp(buf, h265_header, size) == 0)
    {
        fixture->headers_received++;
        return true;
    }

    if (!recovered &&
        size == sizeof(h265_slice_i) &&
        memcmp(buf, h265_slice_i, size) == 0)
    {
        fixture->frames_received++;
        return true;
    }

    if (size == sizeof(h265_slice_p))
    {
        // Parse the delivered sample using a separate bitstream.
        ChiakiBitstream bs;
        ChiakiBitstreamSlice slice;

        uint8_t header[sizeof(h265_header)];

        memcpy(header, h265_header, sizeof(header));

        chiaki_bitstream_init(
            &bs, &fixture->log, CHIAKI_CODEC_H265);

        memset(&bs.h265, -1, sizeof(bs.h265));
        memset(&slice, -1, sizeof(slice));

        const bool changed =
            memcmp(buf, h265_slice_p, size) != 0;

        if (chiaki_bitstream_header(
                &bs, header, sizeof(header)) &&
            chiaki_bitstream_slice(
                &bs, buf, size, &slice) &&
            slice.slice_type == CHIAKI_BITSTREAM_SLICE_P &&
            slice.reference_frame == (recovered ? 1 : 0) &&
            changed == recovered)
        {
            fixture->frames_received++;

            if (recovered)
                fixture->recovered_frames++;

            return true;
        }
    }

    fixture->unexpected_sample = true;
    return false;
}

static ReceiverFixture *fixture_create_with_codec(bool use_h265)
{
    ReceiverFixture *fixture = calloc(1, sizeof(*fixture));

    if (!fixture)
        return NULL;

    const uint8_t *header = use_h265
        ? h265_header
        : h264_header;

    const size_t header_size = use_h265
        ? sizeof(h265_header)
        : sizeof(h264_header);

    ChiakiVideoProfile profile = {0};

    profile.width = 1920;
    profile.height = 1080;
    profile.header_sz = header_size;
    profile.header = malloc(header_size);

    if (!profile.header)
    {
        free(fixture);
        return NULL;
    }

    memcpy(profile.header, header, header_size);

    chiaki_log_init(
        &fixture->log, 0, chiaki_log_cb_print, NULL);

    fixture->session.log = &fixture->log;

    fixture->session.connect_info.video_profile.codec =
        use_h265 ? CHIAKI_CODEC_H265 : CHIAKI_CODEC_H264;

    chiaki_session_set_video_sample_cb(
        &fixture->session,
        use_h265 ? receive_h265_sample : receive_sample,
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

static ReceiverFixture *fixture_create(void)
{
    return fixture_create_with_codec(false);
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

static bool idr_stats_match(
    ReceiverFixture *fixture,
    uint64_t entries,
    uint64_t exits,
    uint64_t skipped,
    uint64_t initial,
    uint64_t retries,
    uint64_t failures)
{
    const GameHubVideoIdrStats stats =
        chiaki_video_receiver_get_idr_stats(
            &fixture->receiver);

    return stats.idr_wait_entries == entries &&
           stats.idr_wait_exits == exits &&
           stats.idr_wait_frames_skipped == skipped &&
           stats.idr_initial_requests == initial &&
           stats.idr_retry_requests == retries &&
           stats.idr_request_failures == failures;
}

static bool reference_stats_match(
    ReceiverFixture *fixture,
    uint64_t replaced,
    uint64_t rejected)
{
    const GameHubVideoReferenceStats stats =
        chiaki_video_receiver_get_reference_stats(
            &fixture->receiver);

    return stats.reference_replaced == replaced &&
           stats.reference_rejected == rejected;
}

// Send a video sample split into two source units.
static bool send_test_sample(
    ReceiverFixture *fixture,
    uint16_t index,
    const uint8_t *sample,
    size_t sample_size)
{
    enum { MAX_SOURCE_PAYLOAD = 64 };

    if (!sample_size || sample_size % 2 != 0 ||
        sample_size / 2 > MAX_SOURCE_PAYLOAD)
        return false;

    const size_t payload_size = sample_size / 2;

    for (uint16_t unit = 0; unit < 2; unit++)
    {
        uint8_t data[MAX_SOURCE_PAYLOAD + 2] = {0};

        memcpy(
            data + 2,
            sample + unit * payload_size,
            payload_size);

        send_encoded_unit(
            fixture,
            index,
            unit,
            data,
            payload_size + 2);
    }

    return true;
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

    // Verify reference rejection independently of FEC failures.
    {
        ReceiverFixture *fixture = fixture_create();
        bool ok = fixture != NULL;

        if (fixture)
        {
            corrupt_requests = 0;
            idr_requests = 0;

            ok = reference_stats_match(
                     fixture, 0, 0) &&
                 reconstruction_stats_match(
                     fixture, 0, 0, 0, 0);

            // No reference frame has been delivered yet.
            ok = send_test_sample(
                     fixture,
                     1,
                     h264_slice_p,
                     sizeof(h264_slice_p)) &&
                 ok;

            ok = reference_stats_match(
                     fixture, 0, 1) &&
                 reconstruction_stats_match(
                     fixture, 1, 0, 0, 0) &&
                 fixture->frames_received == 0 &&
                 missing_total(fixture) == 0 &&
                 ok;

            // A second P-frame must also be rejected.
            ok = send_test_sample(
                     fixture,
                     2,
                     h264_slice_p,
                     sizeof(h264_slice_p)) &&
                 ok;

            ok = reference_stats_match(
                     fixture, 0, 2) &&
                 reconstruction_stats_match(
                     fixture, 2, 0, 0, 0) &&
                 fixture->frames_received == 0 &&
                 missing_total(fixture) == 0 &&
                 ok;

            // An independent I-frame must restore normal delivery.
            send_frame(fixture, 3, 0);

            ok = reference_stats_match(
                     fixture, 0, 2) &&
                 reconstruction_stats_match(
                     fixture, 3, 0, 0, 0) &&
                 fixture->frames_received == 1 &&
                 fixture->headers_received == 1 &&
                 missing_total(fixture) == 0 &&
                 !fixture->unexpected_sample &&
                 ok;

            fixture_destroy(fixture);
        }

        report("reference rejection and recovery", ok);
    }

    // Verify actual H265 reference replacement.
    {
        ReceiverFixture *fixture =
            fixture_create_with_codec(true);

        bool ok = fixture != NULL;

        if (fixture)
        {
            corrupt_requests = 0;
            idr_requests = 0;

            ok = reference_stats_match(
                     fixture, 0, 0) &&
                 reconstruction_stats_match(
                     fixture, 0, 0, 0, 0);

            // Frame 1 becomes an available reference.
            ok = send_test_sample(
                     fixture, 1,
                     h265_slice_i,
                     sizeof(h265_slice_i)) &&
                 ok;

            ok = reference_stats_match(
                     fixture, 0, 0) &&
                 reconstruction_stats_match(
                     fixture, 1, 0, 0, 0) &&
                 fixture->frames_received == 1 &&
                 fixture->recovered_frames == 0 &&
                 fixture->headers_received == 1 &&
                 missing_total(fixture) == 0 &&
                 ok;

            // Frame 2 is absent.
            // Frame 3 initially references frame 2.
            // The receiver must replace it with frame 1.
            ok = send_test_sample(
                     fixture, 3,
                     h265_slice_p,
                     sizeof(h265_slice_p)) &&
                 ok;

            ok = reference_stats_match(
                     fixture, 1, 0) &&
                 reconstruction_stats_match(
                     fixture, 2, 0, 0, 0) &&
                 fixture->frames_received == 2 &&
                 fixture->recovered_frames == 1 &&
                 missing_total(fixture) == 1 &&
                 !fixture->unexpected_sample &&
                 ok;

            // Frame 4 can reference frame 3 normally.
            ok = send_test_sample(
                     fixture, 4,
                     h265_slice_p,
                     sizeof(h265_slice_p)) &&
                 ok;

            ok = reference_stats_match(
                     fixture, 1, 0) &&
                 reconstruction_stats_match(
                     fixture, 3, 0, 0, 0) &&
                 fixture->frames_received == 3 &&
                 fixture->recovered_frames == 1 &&
                 fixture->headers_received == 1 &&
                 missing_total(fixture) == 1 &&
                 corrupt_requests > 0 &&
                 idr_requests == 0 &&
                 !fixture->unexpected_sample &&
                 ok;

            fixture_destroy(fixture);
        }

        report("H265 reference replacement", ok);
    }

    // Verify that repeated state assignments do not
    // count as additional IDR waiting transitions.
    {
        ReceiverFixture *fixture = fixture_create();
        bool ok = fixture != NULL;

        if (fixture)
        {
            ok = idr_stats_match(
                     fixture, 0, 0, 0, 0, 0, 0) &&
                 !chiaki_video_receiver_get_waiting_for_idr(
                     &fixture->receiver);

            chiaki_video_receiver_set_waiting_for_idr(
                &fixture->receiver, false);

            ok = idr_stats_match(
                     fixture, 0, 0, 0, 0, 0, 0) &&
                 ok;

            chiaki_video_receiver_set_waiting_for_idr(
                &fixture->receiver, true);

            ok = idr_stats_match(
                     fixture, 1, 0, 0, 0, 0, 0) &&
                 chiaki_video_receiver_get_waiting_for_idr(
                     &fixture->receiver) &&
                 ok;

            chiaki_video_receiver_set_waiting_for_idr(
                &fixture->receiver, true);

            ok = idr_stats_match(
                     fixture, 1, 0, 0, 0, 0, 0) &&
                 ok;

            chiaki_video_receiver_set_waiting_for_idr(
                &fixture->receiver, false);

            ok = idr_stats_match(
                     fixture, 1, 1, 0, 0, 0, 0) &&
                 !chiaki_video_receiver_get_waiting_for_idr(
                     &fixture->receiver) &&
                 ok;

            chiaki_video_receiver_set_waiting_for_idr(
                &fixture->receiver, false);

            ok = idr_stats_match(
                     fixture, 1, 1, 0, 0, 0, 0) &&
                 ok;

            // Verify a second complete waiting cycle.
            chiaki_video_receiver_set_waiting_for_idr(
                &fixture->receiver, true);

            chiaki_video_receiver_set_waiting_for_idr(
                &fixture->receiver, false);

            ok = idr_stats_match(
                     fixture, 2, 2, 0, 0, 0, 0) &&
                 ok;

            fixture_destroy(fixture);
        }

        report("IDR waiting state transitions", ok);
    }

    // Verify failed and successful initial IDR requests
    // triggered by real FEC reconstruction failures.
    {
        ReceiverFixture *fixture = fixture_create();
        bool ok = fixture != NULL;

        if (fixture)
        {
            corrupt_requests = 0;
            idr_requests = 0;
            idr_send_result = CHIAKI_ERR_UNKNOWN;

            fixture->session.connect_info.enable_idr_on_fec_failure =
                true;

            // Frame 1 remains incomplete.
            send_unit(fixture, 1, 0, 0);

            ok = idr_stats_match(
                     fixture, 0, 0, 0, 0, 0, 0) &&
                 idr_requests == 0 &&
                 ok;

            // Frame 2 triggers the first FEC failure.
            // The test transport rejects the IDR request.
            send_unit(fixture, 2, 0, 0);

            ok = idr_stats_match(
                     fixture, 0, 0, 0, 1, 0, 1) &&
                 reconstruction_stats_match(
                     fixture, 0, 0, 1, 0) &&
                 !chiaki_video_receiver_get_waiting_for_idr(
                     &fixture->receiver) &&
                 idr_requests == 1 &&
                 fixture->frames_received == 0 &&
                 ok;

            // Allow subsequent IDR requests to succeed.
            idr_send_result = CHIAKI_ERR_SUCCESS;

            // Frame 3 triggers the second FEC failure.
            send_unit(fixture, 3, 0, 0);

            ok = idr_stats_match(
                     fixture, 1, 0, 0, 2, 0, 1) &&
                 reconstruction_stats_match(
                     fixture, 0, 0, 2, 0) &&
                 chiaki_video_receiver_get_waiting_for_idr(
                     &fixture->receiver) &&
                 idr_requests == 2 &&
                 fixture->frames_received == 0 &&
                 ok;

            // Completing frame 3 delivers an I-frame.
            // The receiver must leave the waiting state.
            send_unit(fixture, 3, 0, 1);

            ok = idr_stats_match(
                     fixture, 1, 1, 0, 2, 0, 1) &&
                 reconstruction_stats_match(
                     fixture, 1, 0, 2, 0) &&
                 reference_stats_match(
                     fixture, 0, 0) &&
                 !chiaki_video_receiver_get_waiting_for_idr(
                     &fixture->receiver) &&
                 idr_requests == 2 &&
                 corrupt_requests > 0 &&
                 fixture->frames_received == 1 &&
                 fixture->headers_received == 1 &&
                 missing_total(fixture) == 0 &&
                 !fixture->unexpected_sample &&
                 ok;

            fixture_destroy(fixture);
        }

        // Restore the default transport behavior.
        idr_send_result = CHIAKI_ERR_SUCCESS;

        report("IDR initial request failure and recovery", ok);
    }

    // Verify exact IDR retry thresholds and skipped P-frames.
    {
        ReceiverFixture *fixture = fixture_create();
        bool ok = fixture != NULL;

        if (fixture)
        {
            corrupt_requests = 0;
            idr_requests = 0;
            idr_send_result = CHIAKI_ERR_SUCCESS;
            test_now_ms = 10000;

            fixture->session.connect_info.enable_idr_on_fec_failure =
                true;

            // Frame 1 remains incomplete.
            send_unit(fixture, 1, 0, 0);

            const struct
            {
                uint64_t now_ms;
                uint64_t retries;
                uint64_t failures;
                ChiakiErrorCode result;
            } cases[] = {
                {10000, 0, 0, CHIAKI_ERR_SUCCESS},
                {10999, 0, 0, CHIAKI_ERR_SUCCESS},
                {11000, 1, 0, CHIAKI_ERR_SUCCESS},
                {11999, 1, 0, CHIAKI_ERR_SUCCESS},
                {12000, 2, 1, CHIAKI_ERR_UNKNOWN}
            };

            for (size_t i = 0;
                 i < sizeof(cases) / sizeof(cases[0]);
                 i++)
            {
                test_now_ms = cases[i].now_ms;
                idr_send_result = cases[i].result;

                // Frame 2 triggers the initial FEC failure
                // and subsequent initial IDR request.
                // All P-frames must be skipped while waiting.
                ok = send_test_sample(
                         fixture,
                         (uint16_t)(i + 2),
                         h264_slice_p,
                         sizeof(h264_slice_p)) &&
                     ok;

                ok = idr_stats_match(
                         fixture,
                         1, 0, i + 1,
                         1,
                         cases[i].retries,
                         cases[i].failures) &&
                     reconstruction_stats_match(
                         fixture, i + 1, 0, 1, 0) &&
                     reference_stats_match(
                         fixture, 0, 0) &&
                     idr_requests == 1 + cases[i].retries &&
                     fixture->frames_received == 0 &&
                     chiaki_video_receiver_get_waiting_for_idr(
                         &fixture->receiver) &&
                     missing_total(fixture) == 0 &&
                     !fixture->unexpected_sample &&
                     ok;
            }

            // An I-frame ends the waiting state even when
            // another retry would otherwise be due.
            idr_send_result = CHIAKI_ERR_SUCCESS;
            test_now_ms = 13000;

            send_frame(fixture, 7, 0);

            ok = idr_stats_match(
                     fixture, 1, 1, 5, 1, 2, 1) &&
                 reconstruction_stats_match(
                     fixture, 6, 0, 1, 0) &&
                 !chiaki_video_receiver_get_waiting_for_idr(
                     &fixture->receiver) &&
                 idr_requests == 3 &&
                 fixture->frames_received == 1 &&
                 ok;

            // No further request after leaving the waiting state.
            test_now_ms = 14000;

            send_frame(fixture, 8, 0);

            ok = idr_stats_match(
                     fixture, 1, 1, 5, 1, 2, 1) &&
                 reconstruction_stats_match(
                     fixture, 7, 0, 1, 0) &&
                 reference_stats_match(
                     fixture, 0, 0) &&
                 idr_requests == 3 &&
                 fixture->frames_received == 2 &&
                 fixture->headers_received == 1 &&
                 missing_total(fixture) == 0 &&
                 !fixture->unexpected_sample &&
                 ok;

            fixture_destroy(fixture);
        }

        idr_send_result = CHIAKI_ERR_SUCCESS;
        test_now_ms = 10000;

        report("IDR retry timing and skipped frames", ok);
    }

    // Verify the retry path triggered by consecutive FEC failures.
    {
        ReceiverFixture *fixture = fixture_create();
        bool ok = fixture != NULL;

        if (fixture)
        {
            corrupt_requests = 0;
            idr_requests = 0;
            idr_send_result = CHIAKI_ERR_SUCCESS;
            test_now_ms = 20000;

            fixture->session.connect_info.enable_idr_on_fec_failure =
                true;

            send_unit(fixture, 1, 0, 0);
            send_unit(fixture, 2, 0, 0);

            ok = idr_stats_match(
                     fixture, 1, 0, 0, 1, 0, 0) &&
                 reconstruction_stats_match(
                     fixture, 0, 0, 1, 0) &&
                 idr_requests == 1 &&
                 ok;

            // A new FEC failure before the retry threshold.
            test_now_ms = 20999;

            send_unit(fixture, 3, 0, 0);

            ok = idr_stats_match(
                     fixture, 1, 0, 0, 1, 0, 0) &&
                 reconstruction_stats_match(
                     fixture, 0, 0, 2, 0) &&
                 idr_requests == 1 &&
                 ok;

            // Another FEC failure exactly at the threshold.
            test_now_ms = 21000;

            send_unit(fixture, 4, 0, 0);

            ok = idr_stats_match(
                     fixture, 1, 0, 0, 1, 1, 0) &&
                 reconstruction_stats_match(
                     fixture, 0, 0, 3, 0) &&
                 idr_requests == 2 &&
                 chiaki_video_receiver_get_waiting_for_idr(
                     &fixture->receiver) &&
                 fixture->frames_received == 0 &&
                 ok;

            // Complete the I-frame and exit the waiting state.
            send_unit(fixture, 4, 0, 1);

            ok = idr_stats_match(
                     fixture, 1, 1, 0, 1, 1, 0) &&
                 reconstruction_stats_match(
                     fixture, 1, 0, 3, 0) &&
                 reference_stats_match(
                     fixture, 0, 0) &&
                 idr_requests == 2 &&
                 fixture->frames_received == 1 &&
                 fixture->headers_received == 1 &&
                 missing_total(fixture) == 0 &&
                 !chiaki_video_receiver_get_waiting_for_idr(
                     &fixture->receiver) &&
                 !fixture->unexpected_sample &&
                 ok;

            fixture_destroy(fixture);
        }

        idr_send_result = CHIAKI_ERR_SUCCESS;
        test_now_ms = 10000;

        report("IDR retry after consecutive FEC failures", ok);
    }

    // Verify independent reference and IDR telemetry
    // across simultaneous receivers and new sessions.
    {
        ReceiverFixture *first =
            fixture_create_with_codec(true);

        ReceiverFixture *second = fixture_create();

        bool ok = first && second;

        if (ok)
        {
            idr_requests = 0;
            idr_send_result = CHIAKI_ERR_SUCCESS;
            test_now_ms = 10000;

            ok = send_test_sample(
                     first, 1,
                     h265_slice_i,
                     sizeof(h265_slice_i)) &&
                 ok;

            ok = send_test_sample(
                     first, 3,
                     h265_slice_p,
                     sizeof(h265_slice_p)) &&
                 ok;

            // The second receiver rejects a P-frame.
            ok = send_test_sample(
                     second, 1,
                     h264_slice_p,
                     sizeof(h264_slice_p)) &&
                 ok;

            second->session.connect_info.enable_idr_on_fec_failure =
                true;

            // Trigger an initial IDR request and skip a P-frame.
            send_unit(second, 2, 0, 0);

            ok = send_test_sample(
                     second, 3,
                     h264_slice_p,
                     sizeof(h264_slice_p)) &&
                 ok;

            ok = reference_stats_match(first, 1, 0) &&
                 idr_stats_match(first, 0, 0, 0, 0, 0, 0) &&
                 reference_stats_match(second, 0, 1) &&
                 idr_stats_match(second, 1, 0, 1, 1, 0, 0) &&
                 !chiaki_video_receiver_get_waiting_for_idr(
                     &first->receiver) &&
                 chiaki_video_receiver_get_waiting_for_idr(
                     &second->receiver) &&
                 first->frames_received == 2 &&
                 first->recovered_frames == 1 &&
                 second->frames_received == 0 &&
                 idr_requests == 1 &&
                 !first->unexpected_sample &&
                 !second->unexpected_sample &&
                 ok;

            // Recreate the first receiver.
            fixture_destroy(first);
            first = fixture_create_with_codec(true);

            ok = first &&
                 reference_stats_match(first, 0, 0) &&
                 idr_stats_match(first, 0, 0, 0, 0, 0, 0) &&
                 reference_stats_match(second, 0, 1) &&
                 idr_stats_match(second, 1, 0, 1, 1, 0, 0) &&
                 ok;

            // Recreate the second receiver as well.
            fixture_destroy(second);
            second = fixture_create();

            ok = second &&
                 reference_stats_match(second, 0, 0) &&
                 idr_stats_match(second, 0, 0, 0, 0, 0, 0) &&
                 !chiaki_video_receiver_get_waiting_for_idr(
                     &second->receiver) &&
                 ok;
        }

        fixture_destroy(first);
        fixture_destroy(second);

        idr_send_result = CHIAKI_ERR_SUCCESS;
        test_now_ms = 10000;

        report("reference and IDR session isolation", ok);
    }

    // Verify both reference counters through real
    // replacement and rejection paths.
    {
        ReceiverFixture *first =
            fixture_create_with_codec(true);

        ReceiverFixture *second = fixture_create();

        bool ok = first && second;

        if (ok)
        {
            const uint64_t max = UINT64_MAX;

            // Test-only counter seeding.
            first->receiver.reference_stats.reference_replaced =
                max - 1;

            second->receiver.reference_stats.reference_rejected =
                max - 1;

            ok = send_test_sample(
                     first, 1,
                     h265_slice_i,
                     sizeof(h265_slice_i)) &&
                 ok;

            // Reach the replacement counter limit.
            ok = send_test_sample(
                     first, 3,
                     h265_slice_p,
                     sizeof(h265_slice_p)) &&
                 ok;

            ok = reference_stats_match(first, max, 0) &&
                 first->recovered_frames == 1 &&
                 ok;

            // Another successful replacement must not overflow.
            ok = send_test_sample(
                     first, 5,
                     h265_slice_p,
                     sizeof(h265_slice_p)) &&
                 ok;

            ok = reference_stats_match(first, max, 0) &&
                 first->recovered_frames == 2 &&
                 first->frames_received == 3 &&
                 missing_total(first) == 2 &&
                 ok;

            // Reach the rejection counter limit.
            ok = send_test_sample(
                     second, 1,
                     h264_slice_p,
                     sizeof(h264_slice_p)) &&
                 ok;

            ok = reference_stats_match(second, 0, max) &&
                 ok;

            // Another rejection must not overflow.
            ok = send_test_sample(
                     second, 2,
                     h264_slice_p,
                     sizeof(h264_slice_p)) &&
                 ok;

            ok = reference_stats_match(second, 0, max) &&
                 second->frames_received == 0 &&
                 missing_total(second) == 0 &&
                 !first->unexpected_sample &&
                 !second->unexpected_sample &&
                 ok;
        }

        fixture_destroy(first);
        fixture_destroy(second);

        report("reference counter saturation", ok);
    }

    // Verify saturation of all six IDR counters.
    {
        ReceiverFixture *fixture = fixture_create();
        bool ok = fixture != NULL;

        if (fixture)
        {
            const uint64_t max = UINT64_MAX;

            idr_requests = 0;
            idr_send_result = CHIAKI_ERR_UNKNOWN;
            test_now_ms = 30000;

            fixture->session.connect_info.enable_idr_on_fec_failure =
                true;

            // Seed counters near their limit.
            // This fixture is single-threaded.
            fixture->receiver.idr_stats.idr_wait_entries =
                max - 1;

            fixture->receiver.idr_stats.idr_wait_exits =
                max - 1;

            fixture->receiver.idr_stats.idr_wait_frames_skipped =
                max - 1;

            fixture->receiver.idr_stats.idr_initial_requests =
                max - 1;

            fixture->receiver.idr_stats.idr_retry_requests =
                max - 1;

            fixture->receiver.idr_stats.idr_request_failures =
                max - 1;

            // First failed initial request reaches the limit.
            send_unit(fixture, 1, 0, 0);
            send_unit(fixture, 2, 0, 0);

            ok = idr_stats_match(
                     fixture,
                     max - 1, max - 1, max - 1,
                     max, max - 1, max) &&
                 idr_requests == 1 &&
                 ok;

            // A second failure must not overflow.
            send_unit(fixture, 3, 0, 0);

            ok = idr_stats_match(
                     fixture,
                     max - 1, max - 1, max - 1,
                     max, max - 1, max) &&
                 idr_requests == 2 &&
                 ok;

            // A successful initial request enters the waiting
            // state and the next P-frame is skipped.
            idr_send_result = CHIAKI_ERR_SUCCESS;

            ok = send_test_sample(
                     fixture, 4,
                     h264_slice_p,
                     sizeof(h264_slice_p)) &&
                 ok;

            ok = idr_stats_match(
                     fixture,
                     max, max - 1, max,
                     max, max - 1, max) &&
                 idr_requests == 3 &&
                 chiaki_video_receiver_get_waiting_for_idr(
                     &fixture->receiver) &&
                 ok;

            // First retry reaches the retry counter limit.
            idr_send_result = CHIAKI_ERR_UNKNOWN;
            test_now_ms = 31000;

            ok = send_test_sample(
                     fixture, 5,
                     h264_slice_p,
                     sizeof(h264_slice_p)) &&
                 ok;

            ok = idr_stats_match(
                     fixture,
                     max, max - 1, max,
                     max, max, max) &&
                 idr_requests == 4 &&
                 ok;

            // Another failed retry must not overflow.
            test_now_ms = 32000;

            ok = send_test_sample(
                     fixture, 6,
                     h264_slice_p,
                     sizeof(h264_slice_p)) &&
                 ok;

            ok = idr_stats_match(
                     fixture,
                     max, max - 1, max,
                     max, max, max) &&
                 idr_requests == 5 &&
                 fixture->frames_received == 0 &&
                 ok;

            // An I-frame reaches the waiting exit limit.
            idr_send_result = CHIAKI_ERR_SUCCESS;

            send_frame(fixture, 7, 0);

            ok = idr_stats_match(
                     fixture, max, max, max, max, max, max) &&
                 !chiaki_video_receiver_get_waiting_for_idr(
                     &fixture->receiver) &&
                 fixture->frames_received == 1 &&
                 ok;

            // Additional state transitions must not overflow.
            chiaki_video_receiver_set_waiting_for_idr(
                &fixture->receiver, true);

            ok = idr_stats_match(
                     fixture, max, max, max, max, max, max) &&
                 chiaki_video_receiver_get_waiting_for_idr(
                     &fixture->receiver) &&
                 ok;

            chiaki_video_receiver_set_waiting_for_idr(
                &fixture->receiver, false);

            ok = idr_stats_match(
                     fixture, max, max, max, max, max, max) &&
                 reconstruction_stats_match(
                     fixture, 4, 0, 3, 0) &&
                 reference_stats_match(fixture, 0, 0) &&
                 !chiaki_video_receiver_get_waiting_for_idr(
                     &fixture->receiver) &&
                 idr_requests == 5 &&
                 fixture->frames_received == 1 &&
                 fixture->headers_received == 1 &&
                 missing_total(fixture) == 0 &&
                 !fixture->unexpected_sample &&
                 ok;

            fixture_destroy(fixture);
        }

        idr_send_result = CHIAKI_ERR_SUCCESS;
        test_now_ms = 10000;

        report("IDR counter saturation", ok);
    }

    printf("%u/%u integration scenarios passed\n",
           passed, total);

    return passed == total ? EXIT_SUCCESS : EXIT_FAILURE;
}
