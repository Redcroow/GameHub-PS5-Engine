// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include "../lib/src/gamehub_video_loss_impl.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>

int main(void)
{
    const struct
    {
        const char *name;
        uint16_t previous;
        uint16_t current;
        uint32_t expected;
    } cases[] = {
        {"consecutive frames", 100, 101, 0},
        {"single missing frame", 100, 102, 1},
        {"multiple missing frames", 100, 104, 3},
        {"duplicate frame", 100, 100, 0},
        {"older frame", 100, 99, 0},
        {"consecutive wrap", 65535, 0, 0},
        {"single missing at wrap", 65534, 0, 1},
        {"multiple missing at wrap", 65534, 1, 2},
        {"older frame across wrap", 0, 65535, 0},
        {"ambiguous half range", 0, 32768, 0},
        {"maximum forward gap", 0, 32767, 32766},
        {"beyond half range", 0, 32769, 0},
    };

    size_t count = sizeof(cases) / sizeof(cases[0]);
    size_t passed = 0;

    for (size_t i = 0; i < count; i++)
    {
        const uint32_t actual = gamehub_video_missing_between(
            cases[i].previous,
            cases[i].current);

        if (actual != cases[i].expected)
        {
            printf(
                "FAIL: %s (expected=%" PRIu32
                ", actual=%" PRIu32 ")\n",
                cases[i].name,
                cases[i].expected,
                actual);
        }
        else
        {
            printf("PASS: %s\n", cases[i].name);
            passed++;
        }
    }


    // Validate complete sequences rather than isolated index pairs.
    const struct
    {
        const char *name;
        size_t length;
        uint16_t indices[8];
        uint32_t missing[8];
        uint16_t expected_last;
        uint64_t expected_total;
    } sequence_cases[] = {
        {
            "initial arbitrary index",
            1, {40000}, {0}, 40000, 0
        },
        {
            "initial zero index",
            1, {0}, {0}, 0, 0
        },
        {
            "continuous sequence",
            4, {100, 101, 102, 103},
            {0, 0, 0, 0}, 103, 0
        },
        {
            "multiple independent gaps",
            5, {100, 104, 105, 108, 110},
            {0, 3, 0, 2, 1}, 110, 6
        },
        {
            "sequence wrap with losses",
            5, {65533, 65534, 1, 1, 2},
            {0, 0, 2, 0, 0}, 2, 2
        },
        {
            "duplicate and older indices",
            7, {100, 101, 104, 104, 102, 105, 108},
            {0, 0, 2, 0, 0, 0, 2}, 108, 4
        },
        {
            "ambiguous index preserves baseline",
            4, {100, 32868, 101, 103},
            {0, 0, 0, 1}, 103, 1
        },
    };

    const size_t sequence_count =
        sizeof(sequence_cases) / sizeof(sequence_cases[0]);

    count += sequence_count;

    for (size_t i = 0; i < sequence_count; i++)
    {
        GameHubVideoSequenceTracker tracker;
        gamehub_video_sequence_reset(&tracker);

        bool ok = !tracker.initialized &&
                  tracker.missing_total == 0;

        for (size_t j = 0; j < sequence_cases[i].length; j++)
        {
            const uint32_t missing =
                gamehub_video_sequence_observe(
                    &tracker,
                    sequence_cases[i].indices[j]);

            if (missing != sequence_cases[i].missing[j])
                ok = false;
        }

        ok = ok &&
             tracker.initialized &&
             tracker.last_observed ==
                 sequence_cases[i].expected_last &&
             tracker.missing_total ==
                 sequence_cases[i].expected_total;

        printf("%s: %s\n",
               ok ? "PASS" : "FAIL",
               sequence_cases[i].name);

        if (ok)
            passed++;
    }

    // Validate session isolation and explicit reset.
    {
        GameHubVideoSequenceTracker first;
        GameHubVideoSequenceTracker second;

        gamehub_video_sequence_reset(&first);
        gamehub_video_sequence_reset(&second);

        gamehub_video_sequence_observe(&first, 100);
        gamehub_video_sequence_observe(&first, 105);

        gamehub_video_sequence_observe(&second, 500);
        gamehub_video_sequence_observe(&second, 502);

        bool ok = first.missing_total == 4 &&
                  second.missing_total == 1 &&
                  first.last_observed == 105 &&
                  second.last_observed == 502;

        gamehub_video_sequence_reset(&first);

        ok = ok &&
             !first.initialized &&
             first.missing_total == 0 &&
             second.missing_total == 1;

        const uint32_t missing =
            gamehub_video_sequence_observe(&first, 900);

        ok = ok &&
             missing == 0 &&
             first.last_observed == 900 &&
             first.missing_total == 0;

        printf("%s: session isolation and reset\n",
               ok ? "PASS" : "FAIL");

        count++;

        if (ok)
            passed++;
    }

    // Validate counter saturation without losing the sequence baseline.
    {
        GameHubVideoSequenceTracker tracker;
        gamehub_video_sequence_reset(&tracker);

        gamehub_video_sequence_observe(&tracker, 100);

        tracker.missing_total = UINT64_MAX - 2;

        const uint32_t first_missing =
            gamehub_video_sequence_observe(&tracker, 103);

        bool ok = first_missing == 2 &&
                  tracker.missing_total == UINT64_MAX;

        const uint32_t second_missing =
            gamehub_video_sequence_observe(&tracker, 110);

        ok = ok &&
             second_missing == 6 &&
             tracker.missing_total == UINT64_MAX &&
             tracker.last_observed == 110;

        printf("%s: missing counter saturation\n",
               ok ? "PASS" : "FAIL");

        count++;

        if (ok)
            passed++;
    }

    printf("%zu/%zu scenarios passed\n", passed, count);

    return passed == count ? EXIT_SUCCESS : EXIT_FAILURE;
}
