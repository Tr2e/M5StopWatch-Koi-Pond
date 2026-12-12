#pragma once
#include "koi_scene.h"

namespace koi {
void fishInit(Scene& scene);
void fishNotice(Scene& scene);
void fishRebase(float seconds);
void fishStep(Scene& scene, float dt);
void fishDraw(const Scene& scene, RGB* samples);
}
