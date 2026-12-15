// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include <chiaki/session.h>
#include <chiaki/videoreceiver.h>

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

    printf("%u/%u integration scenarios passed\n",
           passed, total);

    return passed == total ? EXIT_SUCCESS : EXIT_FAILURE;
}
