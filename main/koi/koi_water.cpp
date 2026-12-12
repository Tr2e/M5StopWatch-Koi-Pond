#include "koi_water.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#ifdef ESP_PLATFORM
#include "esp_attr.h"
#define KOI_WATER_BSS EXT_RAM_BSS_ATTR
#else
#define KOI_WATER_BSS
#endif

namespace koi {
namespace {
constexpr float pi     = 3.14159265359f;
constexpr float radius = kWidth * .5f;
constexpr float cw = float(kWidth) / kCols, ch = float(kHeight) / kRows;
constexpr int leafSize  = 64;
constexpr float leafUV  = 1.10f;
constexpr int maxSwells = 14;
constexpr float rippleLife = 1.45f;
constexpr float rippleReach = 60.f;
constexpr int rippleBins = int(2 * rippleReach) + 2;
constexpr int maxRippleCells = 20 * 14;
static_assert(maxRippleCells >= (int(2 * rippleReach / cw) + 2) * (int(2 * rippleReach / ch) + 2));
struct RippleCell {
    uint16_t key;
    uint8_t distance[4];
    uint8_t frontLight, returnLight;
};
struct DropRipple {
    float born;
    bool active;
    uint16_t count;
    RippleCell cells[maxRippleCells];
};
struct Pad {
    float x, y, r, aspect, angle, tone;
    float cx, cy, orientation, pitch, bank;
    float sx, sy, vx, vy, yaw, omega, rock, rockRate;
};
struct Swell {
    Point p;
    float born, energy;
    bool feeding;
};
struct Texel {
    uint8_t nx, ny, pigment, alpha;
};
struct Water {
    Texel leaf[leafSize * leafSize];
    int swellCount, lastStroke;
    Swell swells[maxSwells];
    Pad pads[4];
    DropRipple ripples[kMaxPellets];
};
static KOI_WATER_BSS Water water;
static float expTable[1025];
inline float sat(float v)
{
    return std::max(0.f, std::min(1.f, v));
}
inline float square(float a)
{
    return a * a;
}
inline float norm(float x, float y)
{
    return std::sqrt(x * x + y * y);
}
inline float smooth(float lo, float hi, float x)
{
    float t = sat((x - lo) / (hi - lo));
    return t * t * (3.f - 2.f * t);
}
inline uint8_t byte(float c)
{
    return static_cast<uint8_t>(std::max(0.f, std::min(255.f, c + .5f)));
}
inline float decay(float x)
{
    if (x >= 16.f) return 0;
    float idx = std::max(0.f, x) * 64.f;
    int i     = int(idx);
    return expTable[i] + (idx - i) * (expTable[i + 1] - expTable[i]);
}
inline float centreX(int i)
{
    return (i + .5f) * cw;
}
inline float centreY(int j)
{
    return (j + .5f) * ch;
}
inline float seventh(float v)
{
    float v2 = v * v, v3 = v2 * v;
    return v3 * v3 * v;
}
inline float eighth(float v)
{
    float v2 = v * v, v4 = v2 * v2;
    return v4 * v4;
}
float leafRelief(float u, float v)
{
    const float r = norm(u, v), a = std::atan2(v + .035f, u + .14f);
    const float spokes = eighth(.5f + .5f * std::cos(5 * a + .55f * r + .30f * std::sin(2 * a))) *
                         smooth(.10f, .40f, r) * (1 - smooth(.82f, 1.05f, r));
    const float cup = decay(12 * (square(u + .14f) + square(v + .035f))), rim = decay(square((r - .91f) / .12f));
    return .094f * u * v + .095f * v * v + .046f * u * u - .089f * cup + .038f * spokes + .026f * rim;
}
void bakeLeaf()
{
    constexpr float du = 2 * leafUV / (leafSize - 1);
    for (int j = 0; j < leafSize; ++j)
        for (int i = 0; i < leafSize; ++i) {
            const float u = i * du - leafUV, v = j * du - leafUV, r = norm(u, v), a = std::atan2(v, u);
            const float edge     = 1 + .036f * std::sin(3 * a + .2f) + .024f * std::cos(5 * a - .62f);
            const float cleft    = std::abs(v - .035f + .08f * u * u) - std::max(0.f, u + .115f) * .46f;
            const float coverage = smooth(-du * .62f, du * .62f, std::min(edge - r, u > -.115f ? cleft : 1.f));
            Texel& t             = water.leaf[j * leafSize + i];
            t.alpha              = byte(255 * coverage);
            if (!t.alpha) continue;
            const float nx = (leafRelief(u - du, v) - leafRelief(u + du, v)) / (2 * du);
            const float ny = (leafRelief(u, v - du) - leafRelief(u, v + du)) / (2 * du);
            const float ridges =
                seventh(.5f + .5f * std::cos(5 * std::atan2(v + .035f, u + .14f) + .52f * r)) * smooth(.13f, .42f, r);
            const float hub = decay(17 * (square(u + .14f) + square(v + .035f)));
            t.nx            = byte(128 + 116 * std::max(-1.f, std::min(1.f, nx)));
            t.ny            = byte(128 + 116 * std::max(-1.f, std::min(1.f, ny)));
            t.pigment       = byte(255 * sat(.60f + .20f * ridges - .42f * hub - .14f * r + .09f * v));
        }
}
void placePad(Pad& p, float time)
{
    const float a     = time * .91f - p.x * .017f + p.y * .009f,
                b     = time * 1.21f + p.x * .009f + p.y * .016f + p.angle * .19f;
    const float drift = std::sin(a), cross = std::sin(b), ca = std::cos(a), cb = std::cos(b),
                lift = .7f * ca + .3f * cb;
    const float roll = 1.28f - .013f * p.r;
    p.cx          = p.x + p.sx + 4.9f * drift + 1.8f * cross;
    p.cy          = p.y + p.sy + 3.9f * ca + 2.4f * cross;
    p.orientation = p.angle + p.yaw + roll * (.14f * drift + .066f * cb);
    p.pitch       = .14f + roll * (.24f * lift + .070f * cross) + p.rock;
    p.bank        = -.08f + roll * (.16f * cross - .090f * drift) - .48f * p.rock;
}
void propagate(Point p, float energy, float time, bool feeding)
{
    bool near = false;
    for (const auto& pad : water.pads)
        if (square(p.x - pad.x) + square(p.y - pad.y) < square(pad.r + 101)) {
            near = true;
            break;
        }
    if (!near) return;
    if (water.swellCount == maxSwells) {
        std::memmove(water.swells, water.swells + 1, (maxSwells - 1) * sizeof(Swell));
        --water.swellCount;
    }
    water.swells[water.swellCount++] = {p, time, energy, feeding};
}
void advancePads(const Scene& s, float dt)
{
    const Spine& tail = s.spine[44];
    Spine tip         = tail;
    const float swing = 7 * std::sin(s.beat - 6);
    tip.x += -30 * tip.dx + swing * tip.nx;
    tip.y += -30 * tip.dy + swing * tip.ny;
    const int stroke = static_cast<unsigned>(int(std::floor((s.beat - 5.55f) / pi))) & 1u;
    if (stroke != water.lastStroke && s.drive > .26f && s.speed > 20)
        propagate({tip.x, tip.y}, sat(s.speed / 79) * (.38f + .64f * s.drive), s.time, false);
    water.lastStroke = stroke;
    int expired      = 0;
    while (expired < water.swellCount && s.time - water.swells[expired].born > 3.2f) ++expired;
    if (expired) {
        water.swellCount -= expired;
        std::memmove(water.swells, water.swells + expired, water.swellCount * sizeof(Swell));
    }
    const Spine* sources[] = {&s.spine[5], &s.spine[22], &tail, &tip};
    for (auto& p : water.pads) {
        float fx = 0, fy = 0, twist = 0, swell = 0;
        for (int j = 0; j < 4; ++j) {
            const Spine& m = *sources[j];
            const float dx = p.cx - m.x, dy = p.cy - m.y, dist = norm(dx, dy);
            const float falloff = square(sat(1 - dist / (p.r + 48)));
            if (!falloff) continue;
            const float weight = falloff * (j < 2 ? .70f : 1.06f) * sat(s.speed / 72 + .13f);
            const float wake   = j < 2 ? 0.f : .61f * std::sin(s.beat - 5.9f);
            fx += weight * (1.75f * dx / (dist + 3) + m.dx * .85f - m.dy * wake);
            fy += weight * (1.75f * dy / (dist + 3) + m.dy * .85f + m.dx * wake);
            twist += weight * (m.dx * dy - m.dy * dx) / (dist + 3);
        }
        const float ca = std::cos(p.angle), sa = std::sin(p.angle);
        for (int i = 0; i < water.swellCount; ++i) {
            const Swell& w = water.swells[i];
            const float dx = p.cx - w.p.x, dy = p.cy - w.p.y, dist = norm(dx, dy),
                        edge = std::max(0.f, dist - p.r * .66f);
            const float t    = s.time - w.born - edge / (w.feeding ? 42.f : 79.f);
            if (t <= 0 || t > 1.85f || edge >= 96) continue;
            const float base  = 1 - edge / 96;
            const float crest = w.energy * base * std::sqrt(base) * std::sin(5.5f * t) * decay(1.65f * t);
            fx += crest * 2.4f * dx / (dist + 1);
            fy += crest * 2.4f * dy / (dist + 1);
            twist += crest * .5f * (dy * ca - dx * sa) / (dist + 1);
            swell += crest;
        }
        const float gain = std::min(4.4f, 8.5f / std::max(.1f, norm(fx, fy))), stiffness = 10 + 42 / p.r,
                    damping = 3.7f + 5 / p.r;
        p.vx += ((fx * gain - p.sx) * stiffness - p.vx * damping) * dt;
        p.vy += ((fy * gain - p.sy) * stiffness - p.vy * damping) * dt;
        p.sx += p.vx * dt;
        p.sy += p.vy * dt;
        const float spin = std::max(-.21f, std::min(.21f, twist * .15f));
        p.omega += ((spin - p.yaw) * 12 - p.omega * 3.5f) * dt;
        p.yaw += p.omega * dt;
        const float tilt = std::max(-.26f, std::min(.26f, .19f * swell + .069f * (fx * ca + fy * sa)));
        p.rockRate += ((tilt - p.rock) * 21 - 4.1f * p.rockRate) * dt;
        p.rock += p.rockRate * dt;
        placePad(p, s.time);
    }
}
void samplePellets(const Scene& s, Cell* cells)
{
    for (int n = 0; n < kMaxPellets; ++n) {
        const auto& p = s.pellets[n];
        if (!p.active) continue;
        const float gx = p.pos.x / cw - .5f, gy = p.pos.y / ch - .5f;
        const int i = int(std::floor(gx)), j = int(std::floor(gy));
        const float tx = smooth(.29f, .71f, gx - i), ty = smooth(.29f, .71f, gy - j);
        const float visible =
            s.sipping && s.meal == n ? smooth(.12f, 2.8f, norm(s.lip.x - p.pos.x, s.lip.y - p.pos.y)) : 1;
        const float age = s.time - p.born;
        const float landingGlint = decay(3.8f * age);
        const float rocking = std::cos(2.2f * age + p.phase);
        const float sheen = 1 + .24f * landingGlint + .14f * (1 - landingGlint) * rocking;
        for (int dy = 0; dy < 2; ++dy)
            for (int dx = 0; dx < 2; ++dx) {
                const int col = i + dx, row = j + dy;
                if (col < 0 || col >= kCols || row < 0 || row >= kRows) continue;
                const float cover = visible * (dx ? tx : 1 - tx) * (dy ? ty : 1 - ty);
                if (!cover) continue;
                RGB& pcol       = cells[row * kCols + col].subject;
                const float lit = cover * sheen, rest = 1 - cover;
                pcol = {byte(rest * pcol.r + 148 * lit), byte(rest * pcol.g + 107 * lit),
                        byte(rest * pcol.b + 51 * lit)};
            }
    }
}
void samplePad(const Pad& p, RGB* scene)
{
    constexpr float stepX = float(kWidth) / kSW, stepY = float(kHeight) / kSH;
    constexpr float mid = (leafSize - 1) * .5f, scale = mid / leafUV;
    const float hx = std::cos(p.orientation), hy = std::sin(p.orientation);
    const float invU = 1 / (p.r * std::cos(p.pitch)), invV = 1 / (p.r * p.aspect * std::cos(p.bank));
    const float sp = std::sin(p.pitch), sb = std::sin(p.bank), shear = sp * sb * p.aspect;
    const float ux = hx * invU + hy * invV * shear, uy = hy * invU - hx * invV * shear;
    const float vx = -hy * invV, vy = hx * invV;
    const float lightU = -.26f * hx - .31f * hy - sp, lightV = .26f * hy - .31f * hx - sb;
    const float extent = p.r * 1.13f;
    const int x0       = std::max(0, int(std::floor((p.cx - extent) / stepX))),
              x1       = std::min(kSW - 1, int(std::ceil((p.cx + extent) / stepX)));
    const int y0       = std::max(0, int(std::floor((p.cy - extent) / stepY))),
              y1       = std::min(kSH - 1, int(std::ceil((p.cy + extent) / stepY)));
    float du[4], dv[4];
    for (int n = 0; n < 4; ++n) {
        const float ox = (n & 1 ? .25f : -.25f) * stepX, oy = (n & 2 ? .25f : -.25f) * stepY;
        du[n] = ox * ux + oy * uy;
        dv[n] = ox * vx + oy * vy;
    }
    for (int j = y0; j <= y1; ++j)
        for (int i = x0; i <= x1; ++i) {
            const float dx = (i + .5f) * stepX - p.cx, dy = (j + .5f) * stepY - p.cy;
            const float u0 = ux * dx + uy * dy, v0 = vx * dx + vy * dy;
            float alpha = 0, red = 0, green = 0, blue = 0;
            for (int n = 0; n < 4; ++n) {
                const float u = u0 + du[n], v = v0 + dv[n], tx = mid + u * scale, ty = mid + v * scale;
                if (tx < 0 || ty < 0 || tx >= leafSize - 1 || ty >= leafSize - 1) continue;
                const int xi = int(tx), yi = int(ty);
                const float bx = tx - xi, by = ty - yi;
                float coverage = 0, nx = 0, ny = 0, pigment = 0;
                for (int q = 0; q < 4; ++q) {
                    const auto& t = water.leaf[(yi + (q >> 1)) * leafSize + xi + (q & 1)];
                    const float w = ((q & 1) ? bx : 1 - bx) * ((q & 2) ? by : 1 - by) * (t.alpha / 255.f);
                    coverage += w;
                    nx += (int(t.nx) - 128) * w;
                    ny += (int(t.ny) - 128) * w;
                    pigment += t.pigment * w;
                }
                if (coverage < .001f) continue;
                const float inv = 1 / coverage;
                nx *= inv / 116;
                ny *= inv / 116;
                pigment *= inv / 255;
                const float lambert = sat(.55f + .50f * (nx * lightU + ny * lightV) - (.21f * dx + .14f * dy) / p.r);
                const float wet     = decay(12 * (square(nx - lightU) + square(ny - lightV))) *
                                  (.55f + .45f * smooth(.05f, .82f, norm(u, v)));
                const float lit = (.35f + .41f * lambert + .29f * pigment) * p.tone;
                alpha += coverage;
                red += coverage * (20 + 63 * lit + 32 * wet);
                green += coverage * (33 + 102 * lit + 39 * wet);
                blue += coverage * (29 + 69 * lit + 37 * wet);
            }
            if (alpha > 0) {
                auto& dst        = scene[j * kSW + i];
                const float rest = 1 - .25f * alpha;
                dst              = {byte(rest * dst.r + .25f * red), byte(rest * dst.g + .25f * green),
                                    byte(rest * dst.b + .25f * blue)};
            }
        }
}
}

void waterInit(Scene& scene)
{
    std::memset(&water, 0, sizeof water);
    for (int i = 0; i <= 1024; ++i) expTable[i] = std::exp(-float(i) / 64.f);
    constexpr float bed[4][6] = {{97, 345, 26.5f, .95f, -1.05f, .96f},
                                 {61, 370, 13.5f, .91f, .76f, .76f},
                                 {364, 117, 18.8f, .94f, 2.50f, .85f},
                                 {389, 96, 9.4f, .89f, -.42f, .67f}};
    for (int i = 0; i < 4; ++i) {
        auto& p       = water.pads[i];
        const auto& b = bed[i];
        p.x           = b[0];
        p.y           = b[1];
        p.r           = b[2];
        p.aspect      = b[3];
        p.angle       = b[4];
        p.tone        = b[5];
        placePad(p, scene.time);
    }
    bakeLeaf();
}
Point waterLanding(const Scene& s, Point tap)
{
    for (const auto& p : water.pads) {
        const float dx = tap.x - p.cx, dy = tap.y - p.cy, d = norm(dx, dy);
        if (d < p.r + 3) {
            const float a = d > .1f ? std::atan2(dy, dx) : p.angle;
            tap           = {p.cx + (p.r + 4) * std::cos(a), p.cy + (p.r + 4) * std::sin(a)};
        }
    }
    const int col = int(std::floor(tap.x / cw)), row = int(std::floor(tap.y / ch));
    float best    = 1e9f;
    Point landing = tap;
    for (int j = row - 2; j <= row + 2; ++j)
        for (int i = col - 2; i <= col + 2; ++i) {
            const float x = centreX(i), y = centreY(j);
            if (norm(x - radius, y - radius) > radius - .5f * norm(cw, ch)) continue;
            bool leaf = false;
            for (const auto& p : water.pads)
                if (norm(x - p.cx, y - p.cy) < p.r + 2) {
                    leaf = true;
                    break;
                }
            if (leaf) continue;
            float cost = norm(x - tap.x, y - tap.y);
            for (const auto& pellet : s.pellets)
                if (pellet.active && int(std::floor(pellet.pos.x / cw)) == i &&
                    int(std::floor(pellet.pos.y / ch)) == j) {
                    cost += kWidth;
                    break;
                }
            if (cost < best) {
                best    = cost;
                landing = {x, y};
            }
        }
    return landing;
}
void waterDrop(const Scene& s, Point p)
{
    auto* slot = &water.ripples[0];
    for (auto& ripple : water.ripples) {
        if (!ripple.active || s.time - ripple.born >= rippleLife) {
            slot = &ripple;
            break;
        }
        if (ripple.born < slot->born) slot = &ripple;
    }
    slot->born = s.time;
    slot->active = true;
    slot->count = 0;
    const int x0 = std::max(0, int(std::floor((p.x - rippleReach) / cw)));
    const int x1 = std::min(kCols - 1, int(std::floor((p.x + rippleReach) / cw)));
    const int y0 = std::max(0, int(std::floor((p.y - rippleReach) / ch)));
    const int y1 = std::min(kRows - 1, int(std::floor((p.y + rippleReach) / ch)));
    for (int row = y0; row <= y1; ++row)
        for (int col = x0; col <= x1; ++col) {
            auto& cell = slot->cells[slot->count++];
            cell.key = uint16_t(row * kCols + col);
            const float dx = centreX(col) - p.x, dy = centreY(row) - p.y;
            const float facing = .5f - .5f * (.64f * dx + .77f * dy) / std::sqrt(dx * dx + dy * dy + 16.f);
            cell.frontLight = byte(85 + 170 * facing);
            cell.returnLight = byte(255 - 180 * facing);
            for (int n = 0; n < 4; ++n) {
                const float x = dx + (n & 1 ? .25f : -.25f) * cw;
                const float y = dy + (n & 2 ? .25f : -.25f) * ch;
                cell.distance[n] = std::min(int(std::lround(2 * norm(x, y))), rippleBins - 1);
            }
        }
    propagate(p, .92f, s.time, true);
}
void waterSip(const Scene& s)
{
    if (s.meal < 0 || s.meal >= kMaxPellets) return;
    propagate(s.lip, 1.05f, s.time, true);
}
void waterStep(const Scene& s, float dt)
{
    for (auto& ripple : water.ripples)
        if (ripple.active && s.time - ripple.born >= rippleLife) ripple.active = false;
    advancePads(s, dt);
}
void waterRebase(float seconds)
{
    for (auto& ripple : water.ripples)
        if (ripple.active) ripple.born -= seconds;
    for (int i = 0; i < water.swellCount; ++i) water.swells[i].born -= seconds;
}
void waterLeaves(const Scene&, RGB* samples)
{
    for (const auto& p : water.pads) samplePad(p, samples);
}
void waterPellets(const Scene& s, Cell* cells)
{
    samplePellets(s, cells);
}

static uint8_t waveBand(float distance, float centre, float inverseWidth, float amplitude)
{
    const float t = (distance - centre) * inverseWidth;
    return byte(amplitude * square(std::max(0.f, 1 - t * t)));
}

bool waterRipples(const Scene& s, Cell* cells)
{
    if (!cells) return false;
    bool visible = false;
    for (const auto& ripple : water.ripples) {
        const float age = s.time - ripple.born;
        if (!ripple.active || age <= 0 || age >= rippleLife) continue;
        const float front = 32 * age + 5 * (1 - decay(6 * age));
        const float returnAge = std::max(0.f, age - .19f);
        const float rebound = 27 * returnAge + 3 * (1 - decay(5 * returnAge));
        const float fade = (1 - smooth(.79f, rippleLife, age)) / (1 + .014f * front);
        const float frontAmplitude = 255 * fade * smooth(0, .085f, age);
        const float returnAmplitude = 150 * fade * smooth(0, .18f, returnAge);
        const float frontWidth = 1 / (5.4f + 1.3f * age);
        const float returnWidth = 1 / (4.3f + .85f * returnAge);
        uint8_t lead[rippleBins], follow[rippleBins];
        for (int bin = 0; bin < rippleBins; ++bin) {
            lead[bin] = waveBand(.5f * bin, front, frontWidth, frontAmplitude);
            follow[bin] = waveBand(.5f * bin, rebound, returnWidth, returnAmplitude);
        }
        for (int i = 0; i < ripple.count; ++i) {
            const auto& sample = ripple.cells[i];
            unsigned outer = 0, inner = 0;
            for (const auto distance : sample.distance) {
                outer += lead[distance];
                inner += follow[distance];
            }
            if (!(outer | inner)) continue;
            const unsigned light = outer * sample.frontLight + inner * sample.returnLight;
            auto& cell = cells[sample.key];
            const float open = 1 - smooth(8, 86, std::max({cell.subject.r, cell.subject.g, cell.subject.b}));
            const auto level = byte(light * (1.f / (4 * 255)) * open);
            cell.ripple = std::max(cell.ripple, level);
            visible |= level > 0;
        }
    }
    return visible;
}
}
