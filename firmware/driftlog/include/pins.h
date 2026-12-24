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
constexpr int PIN_TFT_DC = 6;   // data / command select
constexpr int PIN_TFT_RST = 5;
constexpr int PIN_TFT_BLK = 4;  // backlight (PWM), off = screen dark

// 74HC165 chain on the analog board: menu buttons -> mute buttons -> gate inputs -> ESP
constexpr int PIN_165_PL = 3;   // parallel load, active LOW
constexpr int PIN_165_CP = 47;  // clock
constexpr int PIN_165_Q7 = 48;  // serial data
// Gate jack J2..J9 (GATE 1..8 on the panel) -> IC6 data input (inverted by an NPN: 0 = gate high)
constexpr uint8_t GATE_BIT[8] = {0, 4, 1, 5, 2, 6, 3, 7};

// Encoder EC11 + its push switch, MIDI in
constexpr int PIN_ENC_A = 39;
constexpr int PIN_ENC_B = 40;
constexpr int PIN_ENC_SW = 41;  // active LOW
constexpr int PIN_MIDI_RX = 13; // J20 -> optocoupler Q9 -> UART1 RX

// SHT45 on J21
constexpr int PIN_I2C_SDA = 38;
constexpr int PIN_I2C_SCL = 14;

constexpr int PIN_STATUS_LED = 1;  // DS3
