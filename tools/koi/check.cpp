#include "koi_fish.h"
#include "koi_pond.h"
#include "koi_water.h"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {
using namespace koi;
constexpr float tick = 1.f / 60.f;

void tickScene(Scene& s)
{
    s.time += tick;
    fishStep(s, tick);
    waterStep(s, tick);
}
void offer(Scene& s, int index, Point p)
{
    auto landing     = waterLanding(s, p);
    s.pellets[index] = {landing, s.time, randomBetween(s, 0, 6.2831853f), true};
    waterDrop(s, landing);
}

void checkFeeding()
{
    for (uint32_t seed = 1; seed <= 8; seed++) {
        Scene s{};
        s.rng  = seed;
        s.meal = -1;
        fishInit(s);
        waterInit(s);
        offer(s, 0, {95, 347});
        fishNotice(s);
        for (int i = 0; i < 180 && s.meal < 0; i++) tickScene(s);
        assert(s.meal == 0);
        offer(s, 1, {s.nose.x + 4, s.nose.y + 4});
        bool opened  = false;
        int previous = 2, swallowed = 0;
        for (int i = 0; i < 60 * 42 && previous; i++) {
            tickScene(s);
            assert(std::isfinite(s.nose.x) && std::isfinite(s.nose.y));
            int live = int(s.pellets[0].active) + int(s.pellets[1].active);
            if (!swallowed && s.pellets[0].active) assert(s.meal == 0);
            if (s.jaw > .8f) opened = true;
            if (live < previous) {
                assert(s.sipping && opened && previous - live == 1);
                assert(s.meal >= 0 && !s.pellets[s.meal].active);
                auto p = s.pellets[s.meal].pos;
                assert(std::hypot(p.x - s.lip.x, p.y - s.lip.y) < 1.2f);
                previous = live;
                swallowed++;
                opened = false;
            }
        }
        assert(swallowed == 2);
    }
}

void checkRipples()
{
    Scene s{};
    waterInit(s);
    const Point origin{233, 233};
    waterDrop(s, origin);
    std::vector<Cell> cells(kCols * kRows + 2);
    cells.front().ripple = 0xad;
    cells.back().ripple = 0xbc;
    const auto sample = [&]() {
        std::fill(cells.begin() + 1, cells.end() - 1, Cell{});
        const bool active = waterRipples(s, cells.data() + 1);
        assert(cells.front().ripple == 0xad && cells.back().ripple == 0xbc);
        double distances = 0;
        int weight = 0;
        for (int row = 0; row < kRows; ++row)
            for (int col = 0; col < kCols; ++col) {
                const int level = cells[1 + row * kCols + col].ripple;
                distances += level * std::hypot((col + .5) * kWidth / kCols - origin.x,
                                                (row + .5) * kHeight / kRows - origin.y);
                weight += level;
            }
        assert(active == (weight > 0));
        return weight ? distances / weight : 0;
    };
    s.time = .20f;
    const double early = sample();
    assert(early > 5);
    s.time = .65f;
    assert(sample() > early + 8);
    assert(cells[1 + (kRows / 2) * kCols + kCols / 2].ripple == 0);
    s.time = .85f;
    sample();
    const auto diagonal = [&](int offset) {
        return cells[1 + (kRows / 2 + offset) * kCols + kCols / 2 + offset].ripple;
    };
    assert(diagonal(-3) > diagonal(2));
    assert(diagonal(1) > diagonal(-2));
    s.time = 2;
    assert(sample() == 0);
    for (int i = 0; i < 30; ++i) waterDrop(s, {i & 1 ? 460.f : 6.f, 223.f + i % 5});
    s.time = 2.4f;
    const double beforeRebase = sample();
    waterRebase(2);
    s.time -= 2;
    assert(std::abs(sample() - beforeRebase) < .1);
}

void savePPM(const char* path, const uint16_t* pixels, int stride)
{
    FILE* f = std::fopen(path, "wb");
    assert(f);
    std::fprintf(f, "P6\n%d %d\n255\n", kWidth, kHeight);
    for (int y = 0; y < kHeight; y++)
        for (int x = 0; x < kWidth; x++) {
            uint16_t c    = pixels[y * stride + x];
            uint8_t rgb[] = {uint8_t((c >> 11) * 255 / 31), uint8_t(((c >> 5) & 63) * 255 / 63),
                             uint8_t((c & 31) * 255 / 31)};
            if (std::fwrite(rgb, 1, 3, f) != 3) std::abort();
        }
    if (std::fclose(f) != 0) std::abort();
}
}

int main(int argc, char** argv)
{
    using namespace koi;
    checkRipples();
    checkFeeding();
    assert(init(12671));
    constexpr int pitch = kWidth + 2;
    std::vector<uint16_t> frame(pitch * kHeight, 0xdead);
    auto* pixels = frame.data() + 1;
    render(pixels, pitch);
    auto initial = frame;
    assert(std::count_if(frame.begin(), frame.end(), [](uint16_t c) { return (c >> 11) > 15 && c != 0xdead; }) > 250);
    assert(pixels[80 * pitch + 233] == 0 && pixels[233 * pitch + 60] == 0);
    std::vector<uint16_t> clean(kWidth * kHeight);
    feed(354, 166);
    for (int i = 0; i < 60 * 15; i++) {
        step(tick);
        if (i % 20) continue;
        render(pixels, pitch);
        std::fill(clean.begin(), clean.end(), 0xbeef);
        render(clean.data(), kWidth);
        assert(std::count(clean.begin(), clean.end(), 0) > kWidth * kHeight * .85);
        for (int y = 0; y < kHeight; y++)
            assert(std::equal(clean.data() + y * kWidth, clean.data() + (y + 1) * kWidth, pixels + y * pitch));
        for (int y = 0; y < kHeight; y++) assert(frame[y * pitch] == 0xdead && frame[y * pitch + pitch - 1] == 0xdead);
        assert(pixels[0] == 0 && pixels[kWidth - 1] == 0);
        for (int y = 0; y < kHeight; ++y)
            for (int x = 0; x < kWidth; ++x)
                if (std::hypot(x + .5 - 233, y + .5 - 233) > 232.5) assert(pixels[y * pitch + x] == 0);
    }
    assert(frame != initial);
    if (argc > 1) savePPM(argv[1], initial.data() + 1, pitch);
    if (argc > 2) {
        assert(init(12671));
        feed(233, 300);
        for (int i = 1; i <= 100; ++i) {
            step(tick);
            if (i != 10 && i != 30 && i != 60 && i != 100) continue;
            render(pixels, pitch);
            char path[1024];
            std::snprintf(path, sizeof path, "%s-%03d.ppm", argv[2], i);
            savePPM(path, pixels, pitch);
        }
    }
    std::puts("Koi checks passed: feeding, expanding/fading ripples, clipping, time rebase, black water and row guards.");
}
