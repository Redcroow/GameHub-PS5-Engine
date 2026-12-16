// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
#include <chiaki/streamconnection.h>
#include <chiaki/ffmpegdecoder.h>
#include "../lib/src/gamehub_native_video_snapshot.h"
#include <atomic>
#include <thread>
#include <cstdio>
#include <cstdlib>

#define CHECK(x) do { if(!(x)) { std::fprintf(stderr, "CHECK failed at line %d: %s\n", __LINE__, #x); std::abort(); } } while(0)

// A separate thread is required: Windows critical sections are recursive.
template<class F> void whileHeld(ChiakiMutex &mutex, F check)
{
    std::atomic<bool> ready{false}, release{false};
    std::thread holder([&] {
        CHECK(chiaki_mutex_lock(&mutex) == CHIAKI_ERR_SUCCESS);
        ready.store(true, std::memory_order_release);
        while(!release.load(std::memory_order_acquire)) std::this_thread::yield();
        CHECK(chiaki_mutex_unlock(&mutex) == CHIAKI_ERR_SUCCESS);
    });
    while(!ready.load(std::memory_order_acquire)) std::this_thread::yield();
    check();
    release.store(true, std::memory_order_release);
    holder.join();
}

int main()
{
    ChiakiStreamConnection connection{};
    CHECK(chiaki_mutex_init(&connection.state_mutex, false) == CHIAKI_ERR_SUCCESS);
    CHECK(chiaki_packet_stats_init(&connection.packet_stats) == CHIAKI_ERR_SUCCESS);
    GameHubStreamTelemetry s{};
    CHECK(chiaki_stream_connection_try_get_telemetry(&connection, &s));
    CHECK(!s.video_available && !s.video_final && !s.bitrate_available);
    CHECK(s.packets_available && s.packets.completed_windows == 0);
    CHECK(s.receiver_epoch == 0);

    auto &packets = connection.packet_stats;
    chiaki_packet_stats_push_generation(&packets, 20, 2);
    chiaki_packet_stats_push_seq(&packets, 1);
    uint64_t received = 0, lost = 0;
    chiaki_packet_stats_get(&packets, false, &received, &lost);
    CHECK(received == 21 && lost == 2);
    CHECK(chiaki_stream_connection_try_get_telemetry(&connection, &s));
    CHECK(s.packets.generation_received_total == 20 && s.packets.generation_lost_total == 2);
    CHECK(s.packets.sequence_received_total == 1 && s.packets.completed_windows == 0);
    chiaki_packet_stats_get(&packets, true, &received, &lost);
    CHECK(received == 21 && lost == 2);
    CHECK(chiaki_stream_connection_try_get_telemetry(&connection, &s));
    CHECK(s.packets.completed_windows == 1 && s.packets.legacy_window_received == 21 && s.packets.legacy_window_lost == 2);
    chiaki_packet_stats_reset(&packets);
    chiaki_packet_stats_push_generation(&packets, 3, 1);
    CHECK(chiaki_stream_connection_try_get_telemetry(&connection, &s));
    CHECK(s.packets.generation_received_total == 23 && s.packets.generation_lost_total == 3);
    CHECK(s.packets.completed_windows == 1);
    chiaki_packet_stats_get(&packets, false, &received, &lost);
    CHECK(received == 3 && lost == 1);
    whileHeld(packets.mutex, [&] {
        CHECK(chiaki_stream_connection_try_get_telemetry(&connection, &s));
        CHECK(!s.packets_available);
    });
    GameHubPacketTelemetry packet_sample{};
    whileHeld(packets.mutex, [&] {
        packet_sample.completed_windows = 99;
        CHECK(!chiaki_packet_stats_try_get_telemetry(&packets, &packet_sample));
        CHECK(packet_sample.completed_windows == 99);
    });
    packets.telemetry.generation_received_total = UINT64_MAX - 1;
    packets.telemetry.generation_lost_total = UINT64_MAX;
    chiaki_packet_stats_push_generation(&packets, 3, 1);
    CHECK(chiaki_packet_stats_try_get_telemetry(&packets, &packet_sample));
    CHECK(packet_sample.generation_received_total == UINT64_MAX && packet_sample.generation_lost_total == UINT64_MAX);

    ChiakiVideoReceiver receiver{};
    CHECK(chiaki_mutex_init(&receiver.frames_lost_mutex, false) == CHIAKI_ERR_SUCCESS);
    CHECK(chiaki_mutex_init(&receiver.waiting_for_idr_mutex, false) == CHIAKI_ERR_SUCCESS);
    receiver.frames_lost_total = 17;
    receiver.sequence_tracker.missing_total = 18;
    receiver.reconstruction_stats = {1,2,3,4};
    receiver.reference_stats = {5,6};
    receiver.idr_stats = {7,8,9,10,11,12};
    receiver.waiting_for_idr = true;
    connection.video_receiver = &receiver;
    connection.telemetry_receiver_epoch = 1;
    connection.measured_bitrate = 19.5;
    connection.telemetry_bitrate_available = true;
    CHECK(chiaki_stream_connection_try_get_telemetry(&connection, &s));
    CHECK(s.receiver_epoch == 1 && s.video_available && !s.video_final);
    CHECK(s.bitrate_available && s.measured_bitrate_mbps == 19.5);
    CHECK(s.video.legacy_frames_lost == 17 && s.video.sequence_missing_total == 18);
    CHECK(s.video.reconstruction.complete_without_fec == 1 && s.video.reconstruction.fec_recovered == 2);
    CHECK(s.video.reconstruction.fec_failed == 3 && s.video.reconstruction.flush_failed == 4);
    CHECK(s.video.reference.reference_replaced == 5 && s.video.reference.reference_rejected == 6);
    CHECK(s.video.idr.idr_wait_entries == 7 && s.video.idr.idr_wait_exits == 8 && s.video.idr.idr_wait_frames_skipped == 9);
    CHECK(s.video.idr.idr_initial_requests == 10 && s.video.idr.idr_retry_requests == 11 && s.video.idr.idr_request_failures == 12);
    CHECK(s.video.waiting_for_idr);
    whileHeld(connection.state_mutex, [&] {
        CHECK(!chiaki_stream_connection_try_get_telemetry(&connection, &s));
        CHECK(s.video_available && s.receiver_epoch == 1);
    });
    whileHeld(receiver.frames_lost_mutex, [&] {
        CHECK(chiaki_stream_connection_try_get_telemetry(&connection, &s));
        CHECK(!s.video_available && s.bitrate_available);
    });
    whileHeld(receiver.waiting_for_idr_mutex, [&] {
        CHECK(chiaki_stream_connection_try_get_telemetry(&connection, &s));
        CHECK(!s.video_available);
    });
    CHECK(chiaki_mutex_lock(&connection.state_mutex) == CHIAKI_ERR_SUCCESS);
    gamehub_store_final_video_locked(&connection);
    connection.video_receiver = nullptr;
    CHECK(chiaki_mutex_unlock(&connection.state_mutex) == CHIAKI_ERR_SUCCESS);
    chiaki_mutex_fini(&receiver.frames_lost_mutex);
    chiaki_mutex_fini(&receiver.waiting_for_idr_mutex);
    CHECK(chiaki_stream_connection_try_get_telemetry(&connection, &s));
    CHECK(s.video_available && s.video_final && s.video.sequence_missing_total == 18);
    CHECK(s.video.idr.idr_request_failures == 12);

    ChiakiStreamConnection other{};
    CHECK(chiaki_mutex_init(&other.state_mutex, false) == CHIAKI_ERR_SUCCESS);
    CHECK(chiaki_packet_stats_init(&other.packet_stats) == CHIAKI_ERR_SUCCESS);
    CHECK(chiaki_stream_connection_try_get_telemetry(&other, &s));
    CHECK(!s.video_available && !s.bitrate_available && s.packets.generation_received_total == 0);
    chiaki_packet_stats_fini(&other.packet_stats);
    chiaki_mutex_fini(&other.state_mutex);
    chiaki_packet_stats_fini(&connection.packet_stats);
    chiaki_mutex_fini(&connection.state_mutex);

    ChiakiFfmpegDecoder decoder{};
    CHECK(chiaki_mutex_init(&decoder.mutex, false) == CHIAKI_ERR_SUCCESS);
    decoder.telemetry = {1,2,3,4,5,6,7,8,9,10,11};
    GameHubFfmpegDecoderStats d{};
    CHECK(chiaki_ffmpeg_decoder_try_get_stats(&decoder, &d));
    CHECK(d.buffer_frames_dropped == 1 && d.latest_frame_dropped == 2);
    CHECK(d.upstream_reported_lost_frames == 3 && d.upstream_negative_loss_reports == 4);
    CHECK(d.send_errors == 5 && d.receive_errors == 6 && d.send_eof == 7 && d.receive_eof == 8);
    CHECK(d.packet_allocation_failures == 9 && d.frame_allocation_failures == 10 && d.buffer_drain_eagain == 11);
    whileHeld(decoder.mutex, [&] {
        CHECK(!chiaki_ffmpeg_decoder_try_get_stats(&decoder, &d));
        CHECK(d.buffer_drain_eagain == 11);
    });
    CHECK(chiaki_ffmpeg_decoder_try_get_stats(&decoder, &d));
    CHECK(d.buffer_frames_dropped == 1);
    CHECK(!chiaki_ffmpeg_decoder_try_get_stats(nullptr, &d));
    CHECK(!chiaki_ffmpeg_decoder_try_get_stats(&decoder, nullptr));
    chiaki_mutex_fini(&decoder.mutex);
    std::puts("[PASS] Native telemetry: mapping, non-destructive reads, saturation, contention, final receiver snapshot and isolation");
    return 0;
}
