#pragma once

#include <cstdint>

namespace GameHub
{

// Accessed exclusively from the GUI thread.
class SessionTransitionState
{
public:
    using Generation = std::uint64_t;

    Generation begin() noexcept
    {
        ++generation_;
        pending_ = true;
        render_drained_ = false;
        recovery_requested_ = false;
        return generation_;
    }

    bool acknowledge(Generation generation) noexcept
    {
        if (!pending_ || generation != generation_ ||
            render_drained_)
            return false;

        render_drained_ = true;
        return true;
    }

    bool requestRecovery(Generation generation) noexcept
    {
        if (!pending_ || generation != generation_ ||
            recovery_requested_)
            return false;

        recovery_requested_ = true;
        return true;
    }

    bool ready() const noexcept
    {
        return pending_ && render_drained_;
    }

    Generation currentGeneration() const noexcept
    {
        return generation_;
    }

    bool finish(Generation generation) noexcept
    {
        if (!ready() || generation != generation_)
            return false;

        pending_ = false;
        render_drained_ = false;
        return true;
    }

private:
    Generation generation_ = 0;
    bool pending_ = false;
    bool render_drained_ = false;
    bool recovery_requested_ = false;
};

}
