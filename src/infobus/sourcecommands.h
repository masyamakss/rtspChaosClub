#pragma once

#include <cstdint>
#include <string>

using StreamId = std::uint64_t;

struct SourceConfig {
    int width = 640;
    int height = 360;
    double cubeSpeed = 1.2;
    double backgroundSpeed = 36;

    std::string resolution() const {
        return std::to_string(width) + "x" + std::to_string(height);
    }
};
