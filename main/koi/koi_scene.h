#pragma once
#include <cstdint>

namespace koi {

constexpr int kWidth = 466, kHeight = 466;
constexpr int kCols = 66, kRows = 46;
constexpr int kSW = 2 * kCols, kSH = 2 * kRows;
constexpr int kMaxPellets = 7;

struct Point {
    float x, y;
};
struct Spine {
    float x, y, dx, dy, nx, ny, width, roll;
};
struct Pellet {
    Point pos;
    float born, phase;
    bool active;
};
struct RGB {
    uint8_t r, g, b;
};

struct Cell {
    RGB subject, emission;
    uint8_t ripple;
};

struct Scene {
    float time;
    uint32_t rng;
    Point nose, lip;
    float yaw, speed, beat, drive, jaw, gill, brake, turnLoad;
    Spine spine[45];
    Pellet pellets[kMaxPellets];
    int meal;
    bool sipping;
};

float randomBetween(Scene& scene, float lo, float hi);
}
