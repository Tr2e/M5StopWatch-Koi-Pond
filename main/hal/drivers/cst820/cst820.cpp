#include "cst820.h"
#include <esp_log.h>
#include <cstring>

static const char* TAG = "CST820";

Cst820::Cst820()
{
}

Cst820::~Cst820()
{
    if (_i2c_dev) {
        i2c_master_bus_rm_device(_i2c_dev);
    }
}

bool Cst820::begin(i2c_master_bus_handle_t bus_handle, uint8_t addr)
{
    _addr = addr;

    i2c_device_config_t dev_cfg{};
    dev_cfg.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    dev_cfg.device_address = _addr;
    dev_cfg.scl_speed_hz = 100000;

    esp_err_t ret = i2c_master_bus_add_device(bus_handle, &dev_cfg, &_i2c_dev);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to add device to I2C bus");
        return false;
    }

    if (!check_communication()) {
        ESP_LOGE(TAG, "Failed to communicate with CST820");
        return false;
    }

    return true;
}

bool Cst820::check_communication()
{
    if (!read_register(REG_CHIP_ID, &_chip_id, 1)) return false;
    if (!read_register(REG_SOFT_VER, &_soft_ver, 1)) return false;

    ESP_LOGI(TAG, "Chip ID: 0x%02x, Soft Ver: 0x%02x", _chip_id, _soft_ver);

    return (_chip_id != 0 && _soft_ver != 0);
}

bool Cst820::read()
{
    uint8_t buf[7];

    if (!read_register(REG_STATUS, buf, 7)) {
        return false;
    }

    _finger_num = buf[2];
    uint8_t event_status = (buf[3] & 0xC0) >> 6;

    _x = ((uint16_t)(buf[3] & 0x0F) << 8) | buf[4];
    _y = ((uint16_t)(buf[5] & 0x0F) << 8) | buf[6];

    if (_finger_num > 0 && (event_status == 0 || event_status == 2)) {
        _pressed = true;
    } else {
        _pressed = false;
    }

    return true;
}

void Cst820::sleep()
{
    uint8_t write_buf[2] = {REG_SLEEP, 0x03};
    i2c_master_transmit(_i2c_dev, write_buf, sizeof(write_buf), -1);
}

bool Cst820::read_register(uint8_t reg, uint8_t* data, size_t len)
{
    return i2c_master_transmit_receive(_i2c_dev, &reg, 1, data, len, 10) == ESP_OK;
}

bool Cst820::write_register(uint8_t reg, uint8_t data)
{
    uint8_t write_buf[2] = {reg, data};
    return i2c_master_transmit(_i2c_dev, write_buf, sizeof(write_buf), -1) == ESP_OK;
}
