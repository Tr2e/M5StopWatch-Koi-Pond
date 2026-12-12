// SPDX-License-Identifier: MIT
#include "koi/koi_pond.h"
#include "koi_board.h"

#include <algorithm>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#ifdef KOI_DEVICE_BENCHMARK
#include "../tools/koi/device_benchmark.h"
#endif

namespace {
struct Tap { int x, y; };
void readTouch(void* arg)
{
    const auto taps = static_cast<QueueHandle_t>(arg);
    TickType_t next = xTaskGetTickCount();
    for (;;) {
        Tap tap;
        if (koi_board::readTap(tap.x, tap.y)) {
            xQueueSend(taps, &tap, 0);
        }
        xTaskDelayUntil(&next, pdMS_TO_TICKS(10));
    }
}
}

extern "C" void app_main()
{
    if (!koi_board::init()) {
        ESP_LOGE("Koi", "Board initialization failed");
        return;
    }
    auto* pixels = static_cast<uint16_t*>(heap_caps_calloc(koi_board::Width * koi_board::Height,
        sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (pixels == nullptr || !koi::init(esp_random())) {
        ESP_LOGE("Koi", "Pond allocation failed");
        heap_caps_free(pixels);
        return;
    }
#ifdef KOI_DEVICE_BENCHMARK
    koiDeviceBenchmark(pixels);
    return;
#endif
    const auto taps = xQueueCreate(8, sizeof(Tap));
    if (taps == nullptr || xTaskCreatePinnedToCore(readTouch, "koi_touch", 3072, taps, 3, nullptr, 1) != pdPASS) {
        ESP_LOGE("Koi", "Touch task allocation failed");
        if (taps) vQueueDelete(taps);
        heap_caps_free(pixels);
        return;
    }
    ESP_LOGI("Koi", "Pond ready: internal free=%u, largest=%u",
             unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
             unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)));

    int64_t previous = esp_timer_get_time();
    int64_t stepCredit = 0, frameCredit = 1000000;
    for (;;) {
        const int64_t now = esp_timer_get_time();
        const int64_t elapsed = std::min<int64_t>(now - previous, 120000);
        previous = now;
        stepCredit += elapsed * 60;
        frameCredit += elapsed * 30;
        Tap tap;
        while (xQueueReceive(taps, &tap, 0) == pdTRUE) {
            koi::feed(static_cast<float>(tap.x), static_cast<float>(tap.y));
        }
        while (stepCredit >= 1000000) {
            koi::step(1.f / 60.f);
            stepCredit -= 1000000;
        }
        if (frameCredit >= 1000000) {
            koi::render(pixels + koi_board::PondLeft, koi_board::Width);
            koi_board::present(pixels);
            frameCredit %= 1000000;
        }
        const int64_t slackUs = (1000000 - stepCredit) / 60 - (esp_timer_get_time() - now);
        vTaskDelay(std::max<int64_t>(1, slackUs / (1000 * portTICK_PERIOD_MS)));
    }
}
