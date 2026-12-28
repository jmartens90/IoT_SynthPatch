// Only the pins this firmware uses (full map: ../bringup/include/pins.h).
#pragma once

// Shared CV bus SPI: DAC124S085 x2 (CV outs), DAC8562 (V/oct, via 74HCT125), TLC5916 (mute LEDs)
constexpr int PIN_BUS_SCLK = 18;
constexpr int PIN_BUS_MOSI = 17;
constexpr int PIN_CS_DAC_LFO1 = 15;
constexpr int PIN_CS_DAC_LFO2 = 21;
constexpr int PIN_CS_DAC_VOCT = 8;
constexpr int PIN_TLC_LE = 16;
constexpr int PIN_TLC_OE = 2;

// PCM1808 audio ADC, ESP32 is I2S master
constexpr int PIN_I2S_MCLK = 35;
constexpr int PIN_I2S_BCK = 36;
constexpr int PIN_I2S_LRCK = 37;
constexpr int PIN_I2S_DIN = 42;

// micro-SD slot on the DFR0664 display module (display SPI bus)
constexpr int PIN_TFT_SCLK = 12;
constexpr int PIN_TFT_MOSI = 11;
constexpr int PIN_TFT_MISO = 9;
constexpr int PIN_TFT_CS = 10;
constexpr int PIN_SD_CS = 7;

// SHT45 on J21
constexpr int PIN_I2C_SDA = 38;
constexpr int PIN_I2C_SCL = 14;

constexpr int PIN_STATUS_LED = 1;  // DS3
