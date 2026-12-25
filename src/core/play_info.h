// What the editor shows about a running scene. Plain data: the editor knows neither the scripts nor the simulation.
#pragma once

#include "core/uuid.h"

#include <cstdint>
#include <string>

namespace vx {

enum class PlayState { Edit, Playing, Paused };

struct ConsoleLine {
    enum class Kind { Info, Warning, Error };
    Kind kind = Kind::Info;
    std::string text;
    std::string file; // below scripts/; empty: none
    int line = 0;
    std::string objectName;
    Uuid object; // whose script it was; null: none
    double time = 0.0;  // seconds since play started
    uint32_t count = 1; // the same line several times in a row
};

} // namespace vx
