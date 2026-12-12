#pragma once

#include "koi_scene.h"

namespace koi {

void waterInit(Scene& scene);
Point waterLanding(const Scene& scene, Point tap);
void waterDrop(const Scene& scene, Point landing);
void waterSip(const Scene& scene);
void waterStep(const Scene& scene, float dt);
void waterRebase(float seconds);
void waterLeaves(const Scene& scene, RGB* samples);
void waterPellets(const Scene& scene, Cell* cells);
bool waterRipples(const Scene& scene, Cell* cells);

}
