// SPDX-License-Identifier: MIT
#pragma once
#include <cstdint>

namespace koi_board {
constexpr int Width = 468;
constexpr int Height = 466;
constexpr int PondLeft = (Width - Height) / 2;

bool init();
void present(const uint16_t* frame);
bool readTap(int& x, int& y);
}
