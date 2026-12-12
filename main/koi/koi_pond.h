#pragma once
#include <cstdint>

namespace koi {

bool init(uint32_t seed);
void feed(float x, float y);
void step(float dt);
void render(uint16_t* frame, int stride);
}
