// Shared settings. Written by the overlay (GL thread), read by the game tick
// (Unity main thread), so every field is atomic and lock-free.
#pragma once

#include <atomic>

namespace settings {

struct Values {
    std::atomic<bool> menuOpen{true};

    std::atomic<bool> speedEnabled{false};
    std::atomic<float> speedMultiplier{1.8f};

    std::atomic<bool> noclip{false};

    std::atomic<bool> visionEnabled{false};
    std::atomic<float> visionMultiplier{3.0f};

    std::atomic<bool> noKillCooldown{false};
};

inline Values v;

}  // namespace settings
