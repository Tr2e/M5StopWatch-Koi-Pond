#include "koi_fish.h"
#include "koi_water.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace koi {
namespace {
constexpr float pi     = 3.14159265358979323846f;
constexpr float center = kWidth * .5f, bodyLength = 169.f, frontLength = bodyLength * .25f;
constexpr float bodyScale = .67f, turningRadius = 73.f;
constexpr int sections = 44;
using std::max;
using std::min;

float smooth(float lo, float hi, float x)
{
    const float t = max(0.f, min(1.f, (x - lo) / (hi - lo)));
    return t * t * (3.f - 2.f * t);
}
float wrap(float a)
{
    return std::remainder(a, 2.f * pi);
}
float distance(Point a, Point b)
{
    const float dx = a.x - b.x, dy = a.y - b.y;
    return std::sqrt(dx * dx + dy * dy);
}
float response(float rate, float dt)
{
    return 1.f - std::exp(-rate * dt);
}
Point shoulder(const Scene& s)
{
    return {s.nose.x - frontLength * std::cos(s.yaw), s.nose.y - frontLength * std::sin(s.yaw)};
}

enum class Mode { Wander, Outward, Outside, Inward, Approach, Sip, Settle };
struct Arrival {
    bool active = false;
    Point start{}, origin{};
    float heading = 0, lead = 0, arc = 0, sign = 0, cursor = 0;
};
struct Motion {
    Mode mode = Mode::Wander;
    Point route{353, 150}, sipStart{};
    float curvature = 0, desiredCurvature = 0, routeUntil = 2.8f;
    float exitAt = 0, excursion = 0, outsideTurn = 1, returnAt = 0;
    float speedAt = 1.9f, glideSpeed = 51, driveGoal = .65f;
    float noticeAt = 0, sipAge = 0, settleUntil = 0, focusUntil = 0;
    bool taken = false;
    Arrival arrival;
} motion;

void wanderPoint(Scene& s)
{
    const float ahead = s.yaw + randomBetween(s, -1.25f, 1.25f), len = randomBetween(s, 100, 178);
    Point route{s.nose.x + len * std::cos(ahead), s.nose.y + len * std::sin(ahead)};
    if (distance(route, {center, center}) > center - 38) {
        const float sign = randomBetween(s, 0, 1) < .5f ? -1.f : 1.f;
        const float a    = std::atan2(s.nose.y - center, s.nose.x - center) + sign * randomBetween(s, .65f, 1.65f);
        const float r    = randomBetween(s, 87, 167);
        route            = {center + r * std::cos(a), center + r * std::sin(a)};
    }
    motion.route      = route;
    motion.routeUntil = s.time + randomBetween(s, 2.2f, 5);
}
void resumeWandering(Scene& s)
{
    motion.mode   = Mode::Wander;
    motion.exitAt = s.time + randomBetween(s, 13, 27);
    wanderPoint(s);
}
Arrival approachRoute(const Scene& s, Point target)
{
    const Point start = shoulder(s);
    const float hx = std::cos(s.yaw), hy = std::sin(s.yaw);
    const float vx = target.x - s.nose.x, vy = target.y - s.nose.y;
    Arrival best;
    if (vx * hx + vy * hy >= -2 && std::abs(vx * hy - vy * hx) < max(7.f, .38f * distance(target, s.nose))) return best;

    float bestCost = std::numeric_limits<float>::infinity();
    for (float lead : {0.f, 46.f, 100.f, 155.f}) {
        for (float sign : {-1.f, 1.f}) {
            const Point origin{start.x + lead * hx - sign * turningRadius * hy,
                               start.y + lead * hy + sign * turningRadius * hx};
            const float rx = target.x - origin.x, ry = target.y - origin.y, d = distance(target, origin);
            if (d <= turningRadius) continue;
            const float line = std::sqrt(d * d - turningRadius * turningRadius);
            if (line < frontLength + 39.f) continue;
            const float tangent = std::atan2(ry, rx) + sign * std::asin(turningRadius / d);
            float sweep         = std::fmod(sign * (tangent - s.yaw), 2 * pi);
            if (sweep < 0) sweep += 2 * pi;
            const float arc = sweep * turningRadius, cost = lead + arc + line;
            if (cost >= bestCost) continue;
            bestCost     = cost;
            best.active  = true;
            best.start   = start;
            best.origin  = origin;
            best.heading = s.yaw;
            best.lead    = lead;
            best.sign    = sign;
            best.arc     = arc;
        }
    }
    return best;
}
Point pointOnApproach(const Arrival& p, float d)
{
    if (d < p.lead) return {p.start.x + d * std::cos(p.heading), p.start.y + d * std::sin(p.heading)};
    const float travel = d - p.lead, a = p.heading + p.sign * min(travel, p.arc) / turningRadius;
    const float straight = max(0.f, travel - p.arc), cs = std::cos(a), sn = std::sin(a);
    return {p.origin.x + p.sign * turningRadius * sn + straight * cs,
            p.origin.y - p.sign * turningRadius * cs + straight * sn};
}
void beginApproach(Scene& s)
{
    float nearest = std::numeric_limits<float>::infinity();
    for (int i = 0; i < kMaxPellets; ++i) {
        const Pellet& p = s.pellets[i];
        if (!p.active) continue;
        const float d = distance(p.pos, s.nose);
        if (d < nearest || (d == nearest && s.meal >= 0 && p.born < s.pellets[s.meal].born)) {
            s.meal  = i;
            nearest = d;
        }
    }
    if (s.meal < 0) return;
    motion.mode    = Mode::Approach;
    motion.arrival = approachRoute(s, s.pellets[s.meal].pos);
}
void steer(Scene& s, Point point, float dt, float cruise, float radius, bool slow)
{
    const Point pivot = shoulder(s);
    const float error = wrap(std::atan2(point.y - pivot.y, point.x - pivot.x) - s.yaw);
    float request     = 2 * std::sin(error) / max(distance(pivot, point), 24.f);
    if (std::abs(error) > pi * .57f) request = std::copysign(1.f / radius, error);
    motion.desiredCurvature = max(-1.f / radius, min(1.f / radius, request));
    const float forward     = .85f + .15f * max(0.f, std::cos(error));
    const float sweep       = std::cos(s.beat - 5.55f);
    const float thrust      = slow ? 1.f : 1.f + s.drive * .12f * (2 * sweep * sweep - 1);
    const float desired =
        (slow ? min(cruise, max(4.f, (distance(s.nose, point) - 4) * 1.07f)) : cruise) * forward * thrust;
    s.speed += (desired - s.speed) * response(slow ? 3.5f : 1.65f, dt);
}

struct BodyRow {
    float u, width, gillWeight, jawLength, jawWidth, along, inverse, kick, turn;
};
BodyRow bodyRows[sections + 1];
struct TangentWeights {
    float kick, turn;
};
TangentWeights midRows[sections];
TangentWeights bendWeights(float u)
{
    return {.058f * u + .64f * std::pow(u, 1.85f), smooth(.13f, .94f, u)};
}
constexpr int trigEntries = 1024;
float sine[trigEntries + 1];
float fastSin(float a)
{
    const float phase = a * (trigEntries / (2 * pi));
    int idx           = static_cast<int>(phase);
    if (static_cast<float>(idx) > phase) --idx;
    const float t = phase - idx;
    const int n   = static_cast<unsigned>(idx) & (trigEntries - 1);
    return sine[n] + t * (sine[n + 1] - sine[n]);
}
float fastCos(float a)
{
    return fastSin(a + pi * .5f);
}

void updatePose(Scene& s)
{
    Point p        = s.nose;
    const float ds = bodyLength / sections;
    auto tangent   = [&](float u, float kick, float turn) {
        const float phase = s.beat - 5.55f * u;
        return s.yaw - s.turnLoad * turn * (.84f + .26f * fastCos(phase)) + kick * s.drive * fastSin(phase);
    };
    for (int i = 0; i <= sections; ++i) {
        const auto& row = bodyRows[i];
        const float a = tangent(row.u, row.kick, row.turn), cs = fastCos(a), sn = fastSin(a);
        const float roll = .13f * s.turnLoad + .045f * fastSin(a + .65f) +
                           s.drive * (.055f + .13f * row.u) * fastSin(s.beat - 5.55f * row.u);
        s.spine[i] = {p.x, p.y, cs, sn, -sn, cs, row.width * (1 + s.gill * row.gillWeight), roll};
        if (i < sections) {
            const float mid = tangent((i + .5f) / sections, midRows[i].kick, midRows[i].turn);
            p.x -= ds * fastCos(mid);
            p.y -= ds * fastSin(mid);
        }
    }
}
void prepareMesh();
}

void fishInit(Scene& s)
{
    prepareMesh();
    motion        = Motion{};
    motion.exitAt = randomBetween(s, 9, 16);
    s.nose        = {277, 206};
    s.yaw         = -.57f;
    s.speed       = 66;
    s.beat        = 3.1f;
    s.drive       = .7f;
    s.jaw         = 0;
    s.gill        = 0;
    s.brake       = 0;
    s.turnLoad    = 0;
    s.meal        = -1;
    s.sipping     = false;
    s.lip         = {s.nose.x + .45f * std::cos(s.yaw), s.nose.y + .45f * std::sin(s.yaw)};
    updatePose(s);
}
void fishNotice(Scene& s)
{
    motion.noticeAt = s.time + randomBetween(s, .32f, .8f);
}
void fishRebase(float seconds)
{
    motion.routeUntil -= seconds;
    motion.exitAt -= seconds;
    motion.returnAt -= seconds;
    motion.speedAt -= seconds;
    motion.noticeAt -= seconds;
    motion.settleUntil -= seconds;
    motion.focusUntil -= seconds;
}
void fishStep(Scene& s, float dt)
{
    for (int i = 0; i < kMaxPellets; ++i) {
        Pellet& p = s.pellets[i];
        if (!p.active || (motion.mode == Mode::Sip && i == s.meal)) continue;
        const float drift = dt * smooth(.22f, .7f, s.time - p.born);
        const Point next{p.pos.x + drift * .69f * std::cos(.58f * s.time + p.phase),
                         p.pos.y + drift * .53f * std::sin(.68f * s.time + p.phase)};
        if (distance(next, {center, center}) < center - 2) p.pos = next;
    }
    if (s.time >= motion.speedAt) {
        const bool kick   = motion.driveGoal < .5f;
        motion.driveGoal  = kick ? randomBetween(s, .64f, 1) : randomBetween(s, .12f, .38f);
        motion.glideSpeed = kick ? randomBetween(s, 56, 84) : randomBetween(s, 22, 45);
        motion.speedAt    = s.time + (kick ? randomBetween(s, .65f, 1.45f) : randomBetween(s, 1.35f, 3.1f));
    }
    if (s.meal < 0 && motion.mode != Mode::Settle && s.time >= motion.noticeAt) beginApproach(s);
    motion.desiredCurvature = 0;
    float effort            = motion.driveGoal;
    if (motion.mode == Mode::Wander) {
        if (s.time >= motion.exitAt) {
            motion.mode           = Mode::Outward;
            motion.excursion      = s.yaw + randomBetween(s, -.78f, .78f);
            constexpr float reach = center + bodyLength + 134;
            motion.route = {center + reach * std::cos(motion.excursion), center + reach * std::sin(motion.excursion)};
        } else if (s.time >= motion.routeUntil || distance(s.nose, motion.route) < 25)
            wanderPoint(s);
    }
    if (motion.mode == Mode::Wander || motion.mode == Mode::Outward || motion.mode == Mode::Inward) {
        const bool transit = motion.mode != Mode::Wander;
        steer(s, motion.route, dt, motion.glideSpeed + (transit ? 21 : 0), transit ? 86 : 98, false);
        if (motion.mode == Mode::Outward &&
            (s.nose.x - center) * std::cos(motion.excursion) + (s.nose.y - center) * std::sin(motion.excursion) >
                center + bodyLength + 67) {
            motion.mode        = Mode::Outside;
            motion.returnAt    = s.time + randomBetween(s, .85f, 2.3f);
            motion.outsideTurn = randomBetween(s, 0, 1) < .5f ? -1.f : 1.f;
        } else if (motion.mode == Mode::Inward && distance(s.nose, {center, center}) < center - 47)
            resumeWandering(s);
    } else if (motion.mode == Mode::Outside) {
        motion.desiredCurvature = motion.outsideTurn / 80;
        s.speed += (49 - s.speed) * response(2, dt);
        if (s.time >= motion.returnAt) {
            motion.mode   = Mode::Inward;
            const float a = motion.excursion + motion.outsideTurn * randomBetween(s, .65f, 1.5f);
            motion.route  = {center + 105 * std::cos(a), center + 105 * std::sin(a)};
        }
    } else if (motion.mode == Mode::Approach) {
        const Point target = s.pellets[s.meal].pos;
        Point guide        = target;
        auto& path         = motion.arrival;
        if (path.active) {
            path.cursor += s.speed * dt;
            const float next = path.cursor + 34;
            if (next < path.lead + path.arc + 28)
                guide = pointOnApproach(path, next);
            else
                path.active = false;
        }
        const float dist = distance(target, s.nose);
        const bool close = !path.active && dist < 78;
        steer(s, guide, dt, path.active ? 69 : 83, path.active ? 64 : 68, close);
        effort         = close ? .19f : .79f;
        const float dx = target.x - s.nose.x, dy = target.y - s.nose.y;
        const float fore = dx * std::cos(s.yaw) + dy * std::sin(s.yaw);
        const float side = std::abs(dy * std::cos(s.yaw) - dx * std::sin(s.yaw));
        if (!path.active && dist < 18.5f && fore >= -2 && side < 6.4f && s.speed < 27) {
            motion.mode     = Mode::Sip;
            motion.sipAge   = 0;
            motion.taken    = false;
            motion.sipStart = target;
        }
    } else if (motion.mode == Mode::Sip) {
        motion.sipAge += dt;
        effort = .10f;
        s.jaw  = smooth(.09f, .245f, motion.sipAge) * (1 - smooth(.32f, .50f, motion.sipAge));
        s.gill = smooth(.21f, .34f, motion.sipAge) * (1 - smooth(.38f, .60f, motion.sipAge));
        s.speed += (1.8f + 2.4f * s.jaw - s.speed) * response(12, dt);
    } else {
        effort = .18f;
        s.speed += (8 - s.speed) * response(2.9f, dt);
        s.gill = .22f * max(0.f, std::sin((s.time - motion.focusUntil) * 9)) *
                 std::exp(-3 * max(0.f, s.time - motion.focusUntil));
        if (s.time >= motion.settleUntil) {
            s.gill = 0;
            resumeWandering(s);
            motion.noticeAt = s.time + .16f;
        }
    }
    const bool stopping =
        motion.mode == Mode::Sip || motion.mode == Mode::Settle ||
        (motion.mode == Mode::Approach && !motion.arrival.active && distance(s.nose, s.pellets[s.meal].pos) < 45);
    s.brake += ((stopping ? 1.f : 0.f) - s.brake) * response(4, dt);
    s.drive += (effort - s.drive) * response(2.8f, dt);
    s.beat += (1 + 3.8f * s.drive + s.speed * .011f) * dt;
    if (s.beat >= 5.55f + 2 * pi) s.beat -= 2 * pi;
    const Point pivot = shoulder(s);
    motion.curvature += (motion.desiredCurvature - motion.curvature) * response(1.f / .22f, dt);
    s.turnLoad += (max(-1.f, min(1.f, motion.desiredCurvature * 76)) - s.turnLoad) * response(1.f / .14f, dt);
    const float advance = s.speed * dt, delta = motion.curvature * advance, middle = s.yaw + delta * .5f;
    s.yaw                = wrap(s.yaw + delta);
    s.nose               = {pivot.x + advance * std::cos(middle) + frontLength * std::cos(s.yaw),
                            pivot.y + advance * std::sin(middle) + frontLength * std::sin(s.yaw)};
    const float lipReach = .45f + 3.65f * s.jaw;
    s.lip                = {s.nose.x + lipReach * std::cos(s.yaw), s.nose.y + lipReach * std::sin(s.yaw)};
    s.sipping            = motion.mode == Mode::Sip;
    if (s.sipping) {
        const float progress = std::pow(smooth(.12f, .34f, motion.sipAge), 1.4f);
        if (motion.sipAge >= .09f && motion.sipAge - dt < .09f) waterSip(s);
        if (!motion.taken) {
            auto& p = s.pellets[s.meal];
            p.pos   = {motion.sipStart.x + (s.lip.x - motion.sipStart.x) * progress,
                       motion.sipStart.y + (s.lip.y - motion.sipStart.y) * progress};
            if (motion.sipAge >= .35f && distance(p.pos, s.lip) < 1.15f) {
                p.active     = false;
                motion.taken = true;
            }
        }
        if (motion.sipAge >= .60f) {
            s.meal             = -1;
            s.sipping          = false;
            motion.mode        = Mode::Settle;
            motion.focusUntil  = s.time;
            motion.settleUntil = s.time + randomBetween(s, .58f, 1.08f);
            s.jaw              = 0;
            s.gill             = .16f;
        }
    }
    updatePose(s);
}

namespace {
constexpr int bodyColumns = 16;
struct BodyMaterial {
    float red, green, blue, gloss, fleck;
};
BodyMaterial material[sections + 1][bodyColumns + 1];
float crown[bodyColumns + 1];

void prepareMesh()
{
    static bool ready = false;
    if (ready) return;
    for (int i = 0; i <= trigEntries; i++) sine[i] = std::sin(2 * pi * i / trigEntries);
    for (int j = 0; j <= bodyColumns; ++j) {
        const float v = 2.f * j / bodyColumns - 1;
        crown[j]      = std::sqrt(max(0.f, 1 - v * v));
    }
    for (int i = 0; i <= sections; ++i) {
        auto& row          = bodyRows[i];
        const float u      = float(i) / sections;
        row.u              = u;
        const auto weights = bendWeights(u);
        row.kick           = weights.kick;
        row.turn           = weights.turn;
        if (i < sections) midRows[i] = bendWeights((i + .5f) / sections);
        row.width      = bodyScale * (49 * std::pow(max(0.f, std::sin(pi * u)), .53f) * (1 - .91f * u) + 3.8f * u * u);
        const float g  = (u - .20f) / .075f;
        row.gillWeight = .10f * std::exp(-g * g);
        row.jawLength  = 4.25f * std::exp(-u / .07f);
        row.jawWidth   = 2.65f * std::exp(-u / .026f);
        row.along      = .57f * std::exp(-11 * u) - .16f * u + .085f * std::sin(9 * u + .6f);
        row.inverse    = 1 / std::sqrt(1 + row.along * row.along);
        for (int j = 0; j <= bodyColumns; ++j) {
            const float v     = 2.f * j / bodyColumns - 1;
            const float stamp = std::sin(17 * u + 2.2f * std::sin(3.7f * v)) + .51f * std::cos(24 * u - 3 * v) +
                                .32f * std::sin(7 * v + 3 * u);
            const float gold = smooth(.05f, 1.19f, stamp), pearl = smooth(1.06f, 1.6f, stamp) * smooth(.10f, .26f, u);
            const float mottling = std::sin(46 * u + 4 * v + 2 * std::cos(8 * v)) + .64f * std::cos(25 * u - 5 * v);
            const float scales   = .94f + .06f * std::cos(48 * pi * u + 2.5f * std::sin(10 * v)) * std::cos(14 * v);
            const float eyeU = (u - .085f) / .016f, eyeV = (std::abs(v) - .74f) / .16f;
            const float eye  = std::exp(-eyeU * eyeU - eyeV * eyeV);
            const float base = (.29f + .71f * crown[j]) * scales * (1 - .88f * eye);
            material[i][j]   = {260 * base, (19 + 77 * gold + 160 * pearl) * base, (5 + 8 * gold + 194 * pearl) * base,
                                .78f + .22f * std::cos(20 * u + 3 * v),
                                smooth(.5f, 1.45f, mottling) * smooth(.13f, .25f, u) * crown[j]};
        }
    }
    ready = true;
}

struct Vertex {
    float x, y, r, g, b;
};
uint8_t channel(float x)
{
    return static_cast<uint8_t>(min(255.f, max(0.f, x)) + .5f);
}
void triangle(RGB* raster, const Vertex& a, const Vertex& b, const Vertex& c)
{
    const float bx = b.x - a.x, by = b.y - a.y, cx = c.x - a.x, cy = c.y - a.y;
    const float det = bx * cy - by * cx;
    if (std::abs(det) < .0001f) return;
    const int x0        = max(0, int(std::ceil(min({a.x, b.x, c.x}) - .5001f)));
    const int x1        = min(kSW - 1, int(std::floor(max({a.x, b.x, c.x}) - .4999f)));
    const int y0        = max(0, int(std::ceil(min({a.y, b.y, c.y}) - .5001f)));
    const int y1        = min(kSH - 1, int(std::floor(max({a.y, b.y, c.y}) - .4999f)));
    const float inverse = 1.f / det;
    for (int y = y0; y <= y1; ++y) {
        const float py = y + .5f - a.y;
        for (int x = x0; x <= x1; ++x) {
            const float px = x + .5f - a.x;
            const float s = (px * cy - py * cx) * inverse, t = (bx * py - by * px) * inverse, q = 1 - s - t;
            if (s < -.0001f || t < -.0001f || q < -.0001f) continue;
            raster[y * kSW + x] = {channel(q * a.r + s * b.r + t * c.r), channel(q * a.g + s * b.g + t * c.g),
                                   channel(q * a.b + s * b.b + t * c.b)};
        }
    }
}
template <int Rows, int Columns, typename Row, typename MakeVertex>
void surface(RGB* raster, Row prepare, MakeVertex vertex)
{
    Vertex strip[2][Columns + 1];
    for (int i = 0; i <= Rows; ++i) {
        const auto row         = prepare(i, float(i) / Rows);
        Vertex* current        = strip[i % 2];
        const Vertex* previous = strip[(i + 1) % 2];
        for (int j = 0; j <= Columns; ++j) {
            current[j] = vertex(row, j, 2.f * j / Columns - 1);
            current[j].x *= float(kSW) / kWidth;
            current[j].y *= float(kSH) / kHeight;
            if (i && j) {
                triangle(raster, previous[j - 1], previous[j], current[j]);
                triangle(raster, previous[j - 1], current[j], current[j - 1]);
            }
        }
    }
}
Vertex finVertex(const Spine& bone, float along, float across, float r, float g, float b)
{
    return {bone.x + bone.dx * along + bone.nx * across, bone.y + bone.dy * along + bone.ny * across, r, g, b};
}
void pectoral(const Scene& s, RGB* dst, float side)
{
    const Spine& bone  = s.spine[14];
    const float stroke = fastSin(s.beat - .6f + side * .48f);
    const float open   = .59f + (.16f + .08f * s.drive) * stroke + .18f * s.brake + .105f * side * s.turnLoad;
    const float face   = side * (bone.nx * .72f + bone.ny * .35f);
    struct FinRow {
        float u, breadth, along, across, feather;
    };
    surface<13, 8>(
        dst,
        [&](int, float u) {
            const float arch = max(0.f, fastSin(pi * u));
            return FinRow{u, 17 * std::pow(arch, .74f), -(16 + 15 * (1 - open)) * u - 15 * u * u,
                          side * (bone.width * .69f + bodyScale * (17 + 43 * open) * u), .66f + .34f * arch};
        },
        [&](const FinRow& row, int, float v) {
            const float feather = (.30f + .70f * (1 - v * v)) * row.feather;
            const float facing  = .12f + .83f * smooth(-.72f, .74f, face + .71f * stroke + .34f * v - .20f * row.u);
            const float ray     = .81f + .19f * fastCos(18 * v + 1.6f * row.u);
            const float glint   = 345 * facing * feather * ray;
            return finVertex(bone, bodyScale * (row.along + v * row.breadth), row.across, 14 + glint,
                             18 + glint * 1.03f, 30 + glint * 1.12f);
        });
}
void tail(const Scene& s, RGB* dst)
{
    const Spine& bone  = s.spine[sections];
    const float bend   = fastSin(s.beat - 6.45f);
    const float lag    = .56f * s.drive * (fastSin(s.beat - 5.55f) - bend) + .11f * s.turnLoad;
    const float fan    = .74f + .29f * fastCos(s.beat - 5.6f);
    const float normal = .72f * bend + .58f * (bone.nx * .7f - bone.ny * .25f);
    struct TailRow {
        float u, u2, spread, white, amber;
    };
    surface<17, 10>(
        dst,
        [&](int, float u) {
            return TailRow{u, u * u, (5 + 20 * u * u) * fan, smooth(.13f, .85f, u), 1 - smooth(.04f, .85f, u)};
        },
        [&](const TailRow& row, int, float v) {
            const float along  = bodyScale * (-row.u * 72 + 22 * row.u2 * (1 - v * v));
            const float across = bodyScale * (42 * row.u2 * lag + v * row.spread);
            const float facing = smooth(-.83f, .88f, normal + v * .46f + .22f * row.u);
            const float rim    = (.32f + .68f * (1 - std::abs(v * v * v))) * (.81f + .19f * fastCos(17 * v));
            const float white  = row.white * rim * (.27f + 1.40f * facing);
            const float amber  = row.amber * (.38f + .92f * facing) * rim;
            return finVertex(bone, along, across, 8 + 239 * white + 243 * amber, 8 + 242 * white + 74 * amber,
                             14 + 253 * white + 7 * amber);
        });
}
void shadeBody(const Scene& s, RGB* dst)
{
    struct MovingRow {
        int i;
        float cx, cy, width, sinRoll, cosRoll;
    };
    const float orbit = s.time * .7f;
    surface<sections, bodyColumns>(
        dst,
        [&](int i, float) {
            const auto& row  = bodyRows[i];
            const auto& bone = s.spine[i];
            return MovingRow{i,
                             bone.x + bone.dx * s.jaw * row.jawLength,
                             bone.y + bone.dy * s.jaw * row.jawLength,
                             bone.width + s.jaw * row.jawWidth,
                             fastSin(bone.roll),
                             fastCos(bone.roll)};
        },
        [&](const MovingRow& row, int j, float v) {
            const auto& bone = s.spine[row.i];
            const auto& rest = bodyRows[row.i];
            const auto& mat  = material[row.i][j];
            const float x = row.cx + bone.nx * v * row.width, y = row.cy + bone.ny * v * row.width;
            const float across  = v * row.cosRoll + crown[j] * row.sinRoll;
            const float nx      = (rest.along * bone.dx + across * bone.nx) * rest.inverse;
            const float ny      = (rest.along * bone.dy + across * bone.ny) * rest.inverse;
            const float nz      = (crown[j] * row.cosRoll - v * row.sinRoll) * rest.inverse;
            const float diffuse = max(0.f, -.50f * nx - .46f * ny + .73f * nz);
            const float h = max(0.f, -.273f * nx - .252f * ny + .928f * nz), h2 = h * h, h4 = h2 * h2, h8 = h4 * h4;
            const float hot   = (h8 * h8) * h4 * h2 * h;
            const float band  = .5f + .5f * fastCos(.032f * x + .018f * y + .9f * fastSin(.021f * y - orbit));
            const float base  = (.35f + 1.22f * diffuse) * (.72f + .28f * band);
            const float gloss = hot * (.42f + 1.02f * band) * mat.gloss, fleck = mat.fleck * (.32f + .68f * hot) * band;
            return Vertex{x, y, mat.red * base + 185 * gloss + 105 * fleck,
                          mat.green * base + 214 * gloss + 146 * fleck, mat.blue * base + 78 * gloss + 117 * fleck};
        });
}
}

void fishDraw(const Scene& s, RGB* samples)
{
    if (distance(s.nose, {center, center}) >= center + bodyLength + 70) return;
    tail(s, samples);
    pectoral(s, samples, -1);
    pectoral(s, samples, 1);
    shadeBody(s, samples);
}
}
