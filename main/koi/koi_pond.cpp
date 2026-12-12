#include "koi_pond.h"
#include "koi_scene.h"
#include "koi_glyphs.h"
#include "koi_fish.h"
#include "koi_water.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <new>
#ifdef ESP_PLATFORM
#include <esp_heap_caps.h>
#ifdef KOI_DEVICE_BENCHMARK
#include <esp_memory_utils.h>
#include <cstdio>
#endif
#endif

namespace koi {
namespace {
constexpr int count  = kCols * kRows;
constexpr int levels = 13;

float unit(float x)
{
    return std::clamp(x, 0.f, 1.f);
}
float smooth(float a, float b, float x)
{
    float t = unit((x - a) / (b - a));
    return t * t * (3.f - 2.f * t);
}
uint8_t byte(float x)
{
    return uint8_t(std::clamp(int(x + .5f), 0, 255));
}
uint8_t mul(int x, int y)
{
    return (x * y + 128 + ((x * y + 128) >> 8)) >> 8;
}
uint8_t mix(int a, int b, int t)
{
    return (a * (256 - t) + b * t + 128) >> 8;
}
RGB blend(RGB a, RGB b, int alpha)
{
    return {mix(a.r, b.r, alpha), mix(a.g, b.g, alpha), mix(a.b, b.b, alpha)};
}
struct Style {
    RGB fill, rim, ink;
    uint8_t fillAlpha, rimAlpha, inkAlpha, glyph;
};
struct Axis {
    uint8_t cell, lightCell, weight, fill, outer, inner, glyphOffset;
};
struct Buffers {
    RGB samples[kSW * kSH];
    Cell cells[count];
    Style styles[count];
    RGB horizontal[count], halo[count];
    Axis xs[kWidth], ys[kHeight];
    int left[kHeight], right[kHeight];
    int columnStart[kCols + 1], rowStart[kRows + 1];
};

Buffers* buf;
Scene scene{};

float overlap(float x, float lo, float hi)
{
    return std::max(0.f, std::min(x + 1, hi) - std::max(x, lo));
}
void prepareAxis(Axis* table, int* starts, int n, int cells, bool vertical)
{
    const float size = float(n) / cells;
    for (int i = 0; i <= cells; ++i) starts[i] = int(std::ceil(i * size - .5f));
    starts[cells] = n;
    for (int x = 0; x < n; ++x) {
        float u = (x + .5f) / size;
        int i = std::min(cells - 1, int(u));
        const int lightCell = std::clamp(int(std::floor(u - .5f)), 0, cells - 2);
        float local = x - i * size;
        float inset = vertical ? 1.1f : 1.f;
        float rim   = vertical ? 1.3f : 1.25f;
        table[x]    = {uint8_t(i), uint8_t(lightCell), byte(255 * unit(u - .5f - lightCell)),
                       byte(255 * overlap(local, inset, size - inset)),
                       byte(255 * overlap(local, rim - .325f, size - rim + .325f)),
                       byte(255 * overlap(local, rim + .325f, size - rim - .325f)),
                       uint8_t(std::clamp(int(std::floor(local + .5f)), 0, vertical ? 9 : 7))};
    }
}
constexpr uint8_t dither[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
uint16_t pack(RGB c, int x, int y)
{
    int bias = std::max({c.r, c.g, c.b}) < 40 ? 7 : 4 + (dither[y & 3][x & 3] >> 1);
    return uint16_t((std::min(31, (c.r + (bias >> 1)) >> 3) << 11) | (std::min(63, (c.g + (bias >> 2)) >> 2) << 5) |
                    std::min(31, (c.b + (bias >> 1)) >> 3));
}
RGB unpack(uint16_t c)
{
    unsigned r = c >> 11, g = (c >> 5) & 63, b = c & 31;
    return {uint8_t(r << 3), uint8_t(g << 2), uint8_t(b << 3)};
}

void prepareGrid()
{
    prepareAxis(buf->xs, buf->columnStart, kWidth, kCols, false);
    prepareAxis(buf->ys, buf->rowStart, kHeight, kRows, true);
    constexpr float radius = kWidth * .5f;
    for (int y = 0; y < kHeight; ++y) {
        const float dy = y + .5f - radius;
        const float span = std::sqrt(std::max(0.f, (radius - .5f) * (radius - .5f) - dy * dy));
        buf->left[y] = int(std::ceil(radius - span - .5f));
        buf->right[y] = int(std::ceil(radius + span - .5f));
    }
}
void prepareCells()
{
    std::memset(buf->samples, 0, sizeof(buf->samples));
    fishDraw(scene, buf->samples);
    waterLeaves(scene, buf->samples);
    std::memset(buf->cells, 0, sizeof(buf->cells));
    for (int row = 0; row < kRows; row++)
        for (int col = 0; col < kCols; col++) {
            const RGB* a                          = buf->samples + 2 * row * kSW + 2 * col;
            const RGB* b                          = a + kSW;
            buf->cells[row * kCols + col].subject = {uint8_t((a[0].r + a[1].r + b[0].r + b[1].r + 2) / 4),
                                                     uint8_t((a[0].g + a[1].g + b[0].g + b[1].g + 2) / 4),
                                                     uint8_t((a[0].b + a[1].b + b[0].b + b[1].b + 2) / 4)};
        }
    waterPellets(scene, buf->cells);
    waterRipples(scene, buf->cells);
    for (int i = 0; i < count; i++) {
        Cell& c      = buf->cells[i];
        Style& style = buf->styles[i];
        style        = {};
        c.emission = {mul(52, c.ripple), mul(88, c.ripple), mul(96, c.ripple)};
        RGB base     = {byte(c.subject.r * 1.27f), byte(c.subject.g * 1.27f), byte(c.subject.b * 1.27f)};
        float peak   = std::max({base.r, base.g, base.b}) / 255.f;
        if (peak < .026f) continue;
        float lum       = (.213f * base.r + .715f * base.g + .072f * base.b) / 255.f;
        float strength  = .75f * peak + .25f * lum;
        style.fill      = base;
        c.emission = {std::max(c.emission.r, base.r), std::max(c.emission.g, base.g), std::max(c.emission.b, base.b)};
        style.fillAlpha = byte(255 * (.14f + .84f * smooth(.09f, .76f, strength)));
        style.rim       = {byte(base.r + 18), byte(base.g + 12), byte(base.b + 9)};
        style.rimAlpha  = byte(255 * (.20f + .66f * smooth(.04f, .60f, strength)));
        style.glyph     = std::max(1, int(std::lround(levels * std::pow(strength, .76f))));
        float dark = smooth(.64f, .87f, lum), leaf = smooth(0, 44, base.g - base.r);
        style.ink      = {byte((base.r * .54f + 119 - 62 * leaf) * (1 - .78f * dark)),
                          byte((base.g * .59f + 94 - 7 * leaf) * (1 - .78f * dark)),
                          byte((base.b * .70f + 67 - 18 * leaf) * (1 - .75f * dark))};
        style.inkAlpha = byte(255 * smooth(.02f, .51f, strength));
    }
}
void restrainedGlow()
{
    for (int y = 0; y < kRows; ++y)
        for (int x = 0; x < kCols; ++x) {
            const int i = y * kCols + x;
            const RGB a = x ? buf->cells[i - 1].emission : RGB{};
            const RGB b = buf->cells[i].emission;
            const RGB c = x + 1 < kCols ? buf->cells[i + 1].emission : RGB{};
            buf->horizontal[i] = {uint8_t((a.r + 2 * b.r + c.r + 2) >> 2),
                                  uint8_t((a.g + 2 * b.g + c.g + 2) >> 2),
                                  uint8_t((a.b + 2 * b.b + c.b + 2) >> 2)};
        }
    for (int y = 0; y < kRows; ++y)
        for (int x = 0; x < kCols; ++x) {
            const int i = y * kCols + x;
            const RGB a = y ? buf->horizontal[i - kCols] : RGB{};
            const RGB b = buf->horizontal[i];
            const RGB c = y + 1 < kRows ? buf->horizontal[i + kCols] : RGB{};
            buf->halo[i] = {uint8_t((a.r + 2 * b.r + c.r + 16) >> 5),
                            uint8_t((a.g + 2 * b.g + c.g + 16) >> 5),
                            uint8_t((a.b + 2 * b.b + c.b + 16) >> 5)};
        }
}
void composite(uint16_t* out, int stride)
{
    if (stride == kWidth) std::memset(out, 0, kWidth * kHeight * sizeof(uint16_t));
    for (int y = 0; y < kHeight; ++y) {
        uint16_t* row = out + y * stride;
        if (stride != kWidth) std::memset(row, 0, kWidth * sizeof(uint16_t));
        const Axis& ay = buf->ys[y];
        RGB lights[kCols];
        bool lit[kCols];
        for (int col = 0; col < kCols; ++col) {
            const int i = ay.lightCell * kCols + col;
            lights[col] = blend(buf->halo[i], buf->halo[i + kCols], ay.weight);
            lit[col] = lights[col].r || lights[col].g || lights[col].b;
        }
        for (int col = 0; col < kCols; ++col) {
            const Style& s = buf->styles[ay.cell * kCols + col];
            const int wave = buf->cells[ay.cell * kCols + col].ripple;
            const bool glow = lit[col] || lit[std::max(0, col - 1)] || lit[std::min(kCols - 1, col + 1)];
            if (!s.fillAlpha && !glow && !wave) continue;
            const int left = std::max(buf->left[y], buf->columnStart[col]);
            const int right = std::min(buf->right[y], buf->columnStart[col + 1]);
            for (int x = left; x < right; ++x) {
                const Axis& ax = buf->xs[x];
                RGB p = glow ? blend(lights[ax.lightCell], lights[ax.lightCell + 1], ax.weight) : RGB{};
                if (wave) {
                    const int fill = mul(ax.fill, ay.fill);
                    const int rim = mul(ax.outer, ay.outer) - mul(ax.inner, ay.inner);
                    const int offset = ay.glyphOffset * 8 + ax.glyphOffset;
                    const int crest = std::clamp((wave - 48) * 3, 0, 255);
                    p = blend(p, {76, 117, 122}, mul(fill, mul(wave, 145)));
                    p = blend(p, {87, 131, 137}, mul(rim, mul(wave, 126)));
                    const int ink = mul(wave, 250);
                    constexpr RGB waveInk{166, 202, 201};
                    p = blend(p, waveInk, mul(glyphMask[14][offset], mul(ink, 255 - crest)));
                    p = blend(p, waveInk, mul(glyphMask[2][offset], mul(ink, crest)));
                }
                if (s.fillAlpha) {
                    const int fill = mul(ax.fill, ay.fill);
                    p = blend(p, s.fill, mul(fill, s.fillAlpha));
                    const int rim = mul(ax.outer, ay.outer) - mul(ax.inner, ay.inner);
                    p = blend(p, s.rim, mul(rim, s.rimAlpha));
                    const int cover = glyphMask[s.glyph][ay.glyphOffset * 8 + ax.glyphOffset];
                    p = blend(p, s.ink, mul(cover, s.inkAlpha));
                }
                row[x] = pack(p, x, y);
            }
        }
    }
}
void drawMouth(uint16_t* out, int stride)
{
    float swell = std::max(scene.jaw, .26f * scene.gill);
    if (swell < .035f) return;
    float hx = std::cos(scene.yaw), hy = std::sin(scene.yaw);
    float width = 1.2f + 2.1f * scene.jaw, depth = .7f + 1.45f * scene.jaw;
    for (int y = std::max(0, int(scene.lip.y) - 13); y <= std::min(kHeight - 1, int(scene.lip.y) + 13); y++)
        for (int x = std::max(buf->left[y], int(scene.lip.x) - 13); x < std::min(buf->right[y], int(scene.lip.x) + 14);
             x++) {
            float dx = x + .5f - scene.lip.x, dy = y + .5f - scene.lip.y;
            float a = dx * hx + dy * hy, b = dy * hx - dx * hy;
            if (a < -11 || a > depth + 1 || std::abs(b) > 4.5f) continue;
            uint16_t& dest = out[y * stride + x];
            RGB c          = unpack(dest);
            if (a < 0) {
                float t = unit(1 + a / 11.f);
                float w = width * t + 4 * (1 - t);
                c       = blend(c, blend({155, 49, 21}, {219, 112, 49}, byte(255 * t)),
                                byte(230 * swell * t * unit(w + .5f - std::abs(b))));
            }
            float d = std::sqrt(a * a / (depth * depth) + b * b / (width * width));
            c       = blend(c, {54, 28, 18}, byte(232 * swell * unit(.5f + (1 - d) * depth)));
            if (a >= -.2f) c = blend(c, {241, 154, 82}, byte(212 * swell * unit(1 - std::abs(d - 1) * depth)));
            dest = pack(c, x, y);
        }
}
}

float randomBetween(Scene& s, float lo, float hi)
{
    s.rng = s.rng * 1664525u + 1013904223u;
    return lo + (hi - lo) * ((s.rng >> 8) * (1.f / 16777216.f));
}
bool init(uint32_t seed)
{
    if (!buf) {
#ifdef ESP_PLATFORM
        static_assert(sizeof(Buffers) <= 128 * 1024);
        void* memory = heap_caps_malloc(sizeof(Buffers), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        if (memory) buf = new (memory) Buffers;
#endif
        if (!buf) buf = new (std::nothrow) Buffers;
    }
    if (!buf) return false;
#if defined(ESP_PLATFORM) && defined(KOI_DEVICE_BENCHMARK)
    std::printf("KOI_MEMORY workspace=%u internal=%d free_internal=%u largest_internal=%u\n",
                unsigned(sizeof(Buffers)), esp_ptr_internal(buf),
                unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
                unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)));
#endif
    scene      = {};
    scene.rng  = seed;
    scene.meal = -1;
    fishInit(scene);
    waterInit(scene);
    prepareGrid();
    return true;
}
void feed(float x, float y)
{
    if (!buf || !std::isfinite(x) || !std::isfinite(y) ||
        std::hypot(x - kWidth * .5f, y - kHeight * .5f) >= kWidth * .5f - 2.f)
        return;
    int slot = -1, active = 0;
    for (int i = 0; i < kMaxPellets; i++) {
        if (scene.pellets[i].active) ++active;
        else if (i != scene.meal && slot < 0)
            slot = i;
    }
    if (slot < 0) return;
    Point pos           = waterLanding(scene, {x, y});
    scene.pellets[slot] = {pos, scene.time, randomBetween(scene, 0, 6.2831853f), true};
    waterDrop(scene, pos);
    if (!active) fishNotice(scene);
}
void step(float dt)
{
    if (!buf || !(dt > 0.f)) return;
    scene.time += dt;
    constexpr float period = 628.3185307f;
    if (scene.time >= period) {
        scene.time -= period;
        for (auto& pellet : scene.pellets) {
            if (pellet.active) pellet.born -= period;
        }
        fishRebase(period);
        waterRebase(period);
    }
    fishStep(scene, dt);
    waterStep(scene, dt);
}
void render(uint16_t* frame, int stride)
{
    if (!buf || !frame || stride < kWidth) return;
    prepareCells();
    restrainedGlow();
    composite(frame, stride);
    drawMouth(frame, stride);
}

}
