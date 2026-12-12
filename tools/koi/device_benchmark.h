#pragma once
#include "koi/koi_pond.h"
#include "koi_board.h"
#include <algorithm>
#include <esp_timer.h>
#include <cstdio>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

inline void koiDeviceBenchmark(uint16_t* pixels)
{
    constexpr int frames = 180, warmup = 24;
    const char* names[] = {"swim", "feed", "seven_pellets", "edge"};
    constexpr int taps[][2] = {{354,166},{95,347},{250,100},{148,220},{320,300},{233,420},{30,233}};
    for (int mode = 0; mode < 4; ++mode) {
        if (!koi::init(12671)) { std::puts("KOI_BENCH allocation failed"); return; }
        int64_t stepTotal = 0, renderTotal = 0, presentTotal = 0;
        int work[frames];
        for (int frame = -warmup; frame < frames; ++frame) {
            const auto begin = esp_timer_get_time();
            if (mode && frame >= 0 && frame % 60 == 0) {
                const int n = mode == 1 ? 1 : 7;
                for (int i = 0; i < n; ++i) {
                    if (mode == 3) koi::feed(i & 1 ? 450 : 16, 200 + i * 10);
                    else koi::feed(taps[i][0], taps[i][1]);
                }
            }
            koi::step(1.f / 60.f);
            koi::step(1.f / 60.f);
            const auto stepped = esp_timer_get_time();
            koi::render(pixels + koi_board::PondLeft, koi_board::Width);
            const auto rendered = esp_timer_get_time();
            koi_board::present(pixels);
            const auto presented = esp_timer_get_time();
            if (frame >= 0) {
                stepTotal += stepped - begin;
                renderTotal += rendered - stepped;
                presentTotal += presented - rendered;
                work[frame] = int(presented - begin);
            }
            vTaskDelay(1);
        }
        std::sort(work, work + frames);
        std::printf("KOI_BENCH mode=%s frames=%d step_us=%.1f render_us=%.1f present_us=%.1f work_us=%.1f p95_us=%d max_us=%d\n",
                    names[mode], frames, double(stepTotal) / frames, double(renderTotal) / frames,
                    double(presentTotal) / frames, double(stepTotal + renderTotal + presentTotal) / frames,
                    work[(frames * 95 + 99) / 100 - 1], work[frames - 1]);
    }
    std::puts("KOI_BENCH DONE");
}
