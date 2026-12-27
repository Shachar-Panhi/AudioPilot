#pragma once

#include <span>

namespace CAM::Effects {

    // base for real-time effects applied to the forwarded audio, one frame per call.
    // process() runs on the RTP thread every frame, so it must not allocate, block or throw.
    class Effect {
    public:
        virtual ~Effect() = default;

        // modifies the frame in place. internal state carries over to the next call
        virtual void process(std::span<float> frame) = 0;

        // clears internal state, e.g. after a gap in the stream or a reset command
        virtual void reset() = 0;

    protected:
        // protected so an effect can't be sliced into a plain Effect, while subclasses stay movable for create()
        Effect() = default;
        Effect(const Effect&) = default;
        Effect& operator=(const Effect&) = default;
        Effect(Effect&&) noexcept = default;
        Effect& operator=(Effect&&) noexcept = default;
    };

} // namespace CAM::Effects
