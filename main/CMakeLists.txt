idf_component_register(
    SRCS main.cpp koi_board.cpp
         koi/koi_pond.cpp koi/koi_fish.cpp koi/koi_water.cpp
         hal/drivers/cst820/cst820.cpp
    INCLUDE_DIRS "."
    PRIV_REQUIRES M5GFX M5PM1 M5IOE1 espressif__i2c_bus
                  esp_driver_gpio esp_driver_i2c esp_hw_support esp_timer heap)
target_compile_options(${COMPONENT_LIB} PRIVATE -O2)
option(KOI_DEVICE_BENCHMARK "Run the fixed on-device timing replay instead of the product" OFF)
if(KOI_DEVICE_BENCHMARK)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE KOI_DEVICE_BENCHMARK=1)
endif()
