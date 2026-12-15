#pragma once

#include <chiaki/ffmpegdecoder.h>
#include <utility>

namespace GameHub
{

inline bool shouldDeferStoredFrame(
    int queue_depth,
    int depth_limit,
    bool synthetic_warmup,
    bool render_busy) noexcept
{
    return queue_depth >= depth_limit ||
           (synthetic_warmup && render_busy);
}

// On success, the pending queue owns the frame.
// On failure, the receiver may already have released it.
template<typename Store>
bool transferStoredFrameToPending(
    AVFrame *&frame,
    double pts,
    float duration,
    Store &&store)
{
    ChiakiFfmpegFrame deferred{};
    deferred.frame = std::exchange(frame, nullptr);
    deferred.pts = pts;
    deferred.duration = duration;
    deferred.recovered = false;

    if (!std::forward<Store>(store)(deferred)) {
        av_frame_free(&deferred.frame);
        return false;
    }

    return true;
}

}
