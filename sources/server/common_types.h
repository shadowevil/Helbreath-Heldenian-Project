#pragma once

#include <cstdint>
#include <cstring>
#include <chrono>
#include <cstdio>
#include "game_geometry.h"
#include "net_constants.h"

#ifdef _WIN32
#endif

/// <summary>Cross-platform millisecond clock on std::chrono::steady_clock, counting from the first use.</summary>
/// <tags>timing, clock, milliseconds</tags>
class GameClock {
private:
    static std::chrono::steady_clock::time_point s_startTime;
    static bool s_initialized;

public:
    static void initialize() {
        if (!s_initialized) {
            s_startTime = std::chrono::steady_clock::now();
            s_initialized = true;
        }
    }

    static uint32_t GetTimeMS() {
        if (!s_initialized) initialize();

        auto now = std::chrono::steady_clock::now();
        auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - s_startTime);
        return static_cast<uint32_t>(elapsed.count());
    }

};
