// SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
// SPDX-License-Identifier: MIT
#include "koi_board.h"
#include "hal/drivers/cst820/cst820.h"

#include <i2c_bus.h>
#include <M5GFX.h>
#include <M5IOE1.h>
#include <M5PM1.h>
#include <lgfx/v1/panel/Panel_AMOLED.hpp>
#include <algorithm>
#include <driver/gpio.h>
#include <esp_attr.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

namespace koi_board {
namespace {
M5PM1 pmic;
M5IOE1 expander;
Cst820 touch;
lgfx::Bus_SPI pixelBus;

class RoundPanel final : public lgfx::Panel_AMOLED {
public:
    RoundPanel()
    {
        _cfg.memory_width = _cfg.memory_height = 480;
        _write_depth = _read_depth = lgfx::color_depth_t::rgb565_2Byte;
    }
    const uint8_t* getInitCommands(uint8_t list) const override
    {
        static constexpr uint8_t commands[] = {
            0x11, CMD_INIT_DELAY, 150, 0xc4, 1, 0x80, 0x35, 1, 0x80,
            0x44, 2, 0x01, 0xd2, 0x53, 1, 0x20, 0x20, 0,
            0x36, 1, 0, 0x3a, 1, 0x55, 0x51, 1, 160, 0xff, 0xff
        };
        return list == 0 ? commands : nullptr;
    }
} panel;

constexpr int RowsPerPacket = 4;
static_assert(Width * RowsPerPacket * sizeof(uint16_t) <= 4092);
DMA_ATTR uint16_t dma[2][Width * RowsPerPacket];

bool setPin(uint8_t pin, int value)
{
    m5ioe1_err_t err;
    expander.digitalWriteWithRes(pin, value, &err);
    return err == M5IOE1_OK;
}

bool resetPin(uint8_t pin)
{
    if (!setPin(pin, 0)) return false;
    vTaskDelay(pdMS_TO_TICKS(10));
    if (!setPin(pin, 1)) return false;
    vTaskDelay(pdMS_TO_TICKS(50));
    return true;
}

bool powerUp(i2c_master_bus_handle_t bus)
{
    if (pmic.begin(bus) != M5PM1_OK || pmic.setI2cSleepTime(0) != M5PM1_OK ||
        pmic.wdtSet(0) != M5PM1_OK || pmic.ldoSetPowerHold(true) != M5PM1_OK ||
        pmic.setChargeEnable(true) != M5PM1_OK ||
        pmic.gpioSet(M5PM1_GPIO_NUM_3, M5PM1_GPIO_MODE_OUTPUT, 0, M5PM1_GPIO_PULL_NONE,
                     M5PM1_GPIO_DRIVE_PUSHPULL) != M5PM1_OK) return false;

    if (expander.begin(bus, 0x4f, M5IOE1_I2C_FREQ_400K, M5IOE1_INT_MODE_DISABLED) != M5IOE1_OK &&
        expander.begin(bus, 0x6f, M5IOE1_I2C_FREQ_400K, M5IOE1_INT_MODE_DISABLED) != M5IOE1_OK) return false;
    if (expander.setI2cSleepTime(0) != M5IOE1_OK) return false;
    constexpr uint8_t rail = M5IOE1_PIN_8, oledReset = M5IOE1_PIN_5, touchReset = M5IOE1_PIN_4;
    const uint8_t pins[] = {rail, oledReset, touchReset, M5IOE1_PIN_1, M5IOE1_PIN_3, M5IOE1_PIN_9, M5IOE1_PIN_10};
    for (uint8_t pin : pins) {
        m5ioe1_err_t err;
        expander.pinModeWithRes(pin, OUTPUT, &err);
        if (err != M5IOE1_OK) return false;
    }
    if (!setPin(M5IOE1_PIN_1, 0) || !setPin(M5IOE1_PIN_3, 0) ||
        !setPin(M5IOE1_PIN_9, 0) || !setPin(M5IOE1_PIN_10, 0)) return false;
    if (gpio_set_direction(GPIO_NUM_14, GPIO_MODE_OUTPUT) != ESP_OK ||
        gpio_set_level(GPIO_NUM_14, 0) != ESP_OK) return false;

    for (int retry = 0; retry < 8; ++retry) {
        if (!setPin(rail, 1)) return false;
        vTaskDelay(pdMS_TO_TICKS(30));
        if (expander.digitalRead(rail) == 1) return resetPin(oledReset) && resetPin(touchReset);
    }
    return false;
}
}

bool init()
{
    i2c_master_bus_config_t cfg{};
    cfg.i2c_port = I2C_NUM_0;
    cfg.sda_io_num = GPIO_NUM_47;
    cfg.scl_io_num = GPIO_NUM_48;
    cfg.clk_source = I2C_CLK_SRC_DEFAULT;
    cfg.glitch_ignore_cnt = 7;
    cfg.flags.enable_internal_pullup = true;
    i2c_master_bus_handle_t i2c = nullptr;
    if (i2c_new_master_bus(&cfg, &i2c) != ESP_OK || !powerUp(i2c) || !touch.begin(i2c)) return false;

    auto spi = pixelBus.config();
    spi.spi_host = SPI2_HOST;
    spi.spi_mode = 0;
    spi.spi_3wire = true;
    spi.dma_channel = SPI_DMA_CH_AUTO;
    spi.freq_write = 80000000;
    spi.freq_read = 10000000;
    spi.pin_sclk = 40;
    spi.pin_io0 = 41;
    spi.pin_io1 = 42;
    spi.pin_io2 = 46;
    spi.pin_io3 = 45;
    pixelBus.config(spi);

    auto lcd = panel.config();
    lcd.pin_cs = 39;
    lcd.pin_rst = -1;
    lcd.panel_width = Width;
    lcd.panel_height = Height;
    lcd.offset_x = 6;
    lcd.offset_y = 0;
    lcd.readable = false;
    panel.config(lcd);
    panel.setBus(&pixelBus);
    lgfx::pinMode(38, lgfx::pin_mode_t::input_pullup);
    if (!panel.init(false)) return false;
    panel.setRotation(0);
    ESP_LOGI("Koi", "CO5300 468x466, CST820, native RGB565 pond");
    return true;
}

void present(const uint16_t* frame)
{
    panel.beginTransaction();
    panel.setWindow(0, 0, Width - 1, Height - 1);
    panel.start_qspi();
    pixelBus.wait();
    unsigned bank = 0;
    for (int row = 0; row < Height; row += RowsPerPacket) {
        const int pixels = std::min(Height - row, RowsPerPacket) * Width;
        const auto* src = frame + row * Width;
        for (int i = 0; i < pixels; ++i) dma[bank][i] = __builtin_bswap16(src[i]);
        pixelBus.writeBytes(reinterpret_cast<uint8_t*>(dma[bank]), pixels * 2, false, true);
        bank ^= 1;
    }
    pixelBus.wait();
    panel.end_qspi();
    panel.endTransaction();
    static bool visible = false;
    if (!visible) {
        static constexpr uint8_t displayOn[] = {0x29, 0, 0xff, 0xff};
        panel.command_list(displayOn);
        visible = true;
    }
}

bool readTap(int& x, int& y)
{
    static bool tracking = false, cancelled = false;
    static int startX = 0, startY = 0, lastX = 0, lastY = 0;
    if (!touch.read()) return false;
    if (touch.getFingerNum() > 1) cancelled = true;
    if (touch.isPressed()) {
        const int px = static_cast<int>(touch.getX()) - PondLeft;
        const int py = touch.getY();
        const int dx = px - Height / 2, dy = py - Height / 2;
        if (px < 0 || px >= Height || py < 0 || py >= Height || dx*dx + dy*dy >= 231*231) cancelled = true;
        if (!tracking) { startX = px; startY = py; }
        const int mx = px - startX, my = py - startY;
        if (mx*mx + my*my > 25*25) cancelled = true;
        lastX = px; lastY = py; tracking = true;
        return false;
    }
    if (touch.getFingerNum() != 0) return false;
    const bool tapped = tracking && !cancelled;
    x = lastX; y = lastY;
    tracking = cancelled = false;
    return tapped;
}
}
