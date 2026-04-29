#include <Arduino.h>
#include <Wire.h>
#include <driver/i2s.h>
#include <math.h>

// ES3C28P pins, matching roboface5.
constexpr int PIN_I2C_SDA = 16;
constexpr int PIN_I2C_SCL = 15;
constexpr uint8_t ES8311_ADDR = 0x18;

constexpr int PIN_I2S_MCLK = 4;
constexpr int PIN_I2S_BCLK = 5;
constexpr int PIN_I2S_DIN  = 6;  // ES8311 ASDOUT / schematic net I2S_DO.
constexpr int PIN_I2S_LRCK = 7;

constexpr uint32_t SAMPLE_RATE = 16000;
constexpr uint32_t MCLK_RATE = SAMPLE_RATE * 256;
constexpr size_t SAMPLE_COUNT = 512;
constexpr uint32_t REPORT_EVERY_MS = 250;

bool writeCodec(uint8_t reg, uint8_t value) {
    Wire.beginTransmission(ES8311_ADDR);
    Wire.write(reg);
    Wire.write(value);
    return Wire.endTransmission() == 0;
}

uint8_t readCodec(uint8_t reg) {
    Wire.beginTransmission(ES8311_ADDR);
    Wire.write(reg);
    Wire.endTransmission(false);
    Wire.requestFrom(ES8311_ADDR, (uint8_t)1);
    return Wire.available() ? Wire.read() : 0;
}

bool initCodecForMic() {
    Wire.beginTransmission(ES8311_ADDR);
    if (Wire.endTransmission() != 0) {
        Serial.println(F("[MicMeter] ES8311 not found"));
        return false;
    }

    writeCodec(0x00, 0x1F);
    delay(20);
    writeCodec(0x00, 0x00);

    // ESP32 drives MCLK at 256 Fs = 4.096 MHz for 16 kHz audio.
    // These divider values are from the ES8311 4.096 MHz / 16 kHz table.
    writeCodec(0x01, 0x3F);  // Enable codec clocks, use MCLK pin.
    writeCodec(0x02, 0x08);  // pre_div=1, pre_mult=1.
    writeCodec(0x03, 0x10);  // ADC oversampling.
    writeCodec(0x04, 0x10);  // DAC oversampling.
    writeCodec(0x05, 0x00);  // ADC/DAC dividers.
    writeCodec(0x06, 0x03);  // BCLK divider.
    writeCodec(0x07, 0x00);
    writeCodec(0x08, 0xFF);  // LRCK divider low byte.

    writeCodec(0x09, 0x0C);  // 16-bit I2S DAC input format.
    writeCodec(0x0A, 0x0C);  // 16-bit I2S ADC output format.
    writeCodec(0x0B, 0x00);
    writeCodec(0x0C, 0x00);
    writeCodec(0x0D, 0x01);  // Power up analog blocks.
    writeCodec(0x0E, 0x02);  // Enable PGA and ADC modulator.
    writeCodec(0x12, 0x00);
    writeCodec(0x13, 0x10);
    writeCodec(0x14, 0x1A);  // Analog mic input, max PGA gain.
    writeCodec(0x15, 0x00);
    writeCodec(0x16, 0x24);  // ADC gain scale.
    writeCodec(0x17, 0xC8);  // ADC digital volume.
    writeCodec(0x1B, 0x0A);
    writeCodec(0x1C, 0x6A);  // ADC EQ bypass, DC offset cancellation.
    writeCodec(0x31, 0x60);  // Mute DAC path; ADC capture stays enabled.
    writeCodec(0x37, 0x08);  // DAC EQ bypass.
    writeCodec(0x00, 0x80);  // Start codec state machine.

    Serial.printf("[MicMeter] ES8311 chip ID: 0x%02X\n", readCodec(0xFD));
    Serial.printf("[MicMeter] ES8311 clk regs: 01=%02X 02=%02X 03=%02X 06=%02X 07=%02X 08=%02X\n",
                  readCodec(0x01), readCodec(0x02), readCodec(0x03),
                  readCodec(0x06), readCodec(0x07), readCodec(0x08));
    Serial.printf("[MicMeter] ES8311 adc regs: 0A=%02X 0D=%02X 0E=%02X 14=%02X 16=%02X 17=%02X\n",
                  readCodec(0x0A), readCodec(0x0D), readCodec(0x0E),
                  readCodec(0x14), readCodec(0x16), readCodec(0x17));
    return true;
}

bool initI2SMic() {
    i2s_config_t config = {
        .mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_RX),
        .sample_rate = SAMPLE_RATE,
        .bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT,
        .channel_format = I2S_CHANNEL_FMT_ONLY_LEFT,
        .communication_format = I2S_COMM_FORMAT_STAND_I2S,
        .intr_alloc_flags = ESP_INTR_FLAG_LEVEL1,
        .dma_buf_count = 4,
        .dma_buf_len = 128,
        .use_apll = false,
        .tx_desc_auto_clear = false,
        .fixed_mclk = MCLK_RATE
    };

    i2s_pin_config_t pins = {
        .mck_io_num = PIN_I2S_MCLK,
        .bck_io_num = PIN_I2S_BCLK,
        .ws_io_num = PIN_I2S_LRCK,
        .data_out_num = I2S_PIN_NO_CHANGE,
        .data_in_num = PIN_I2S_DIN
    };

    esp_err_t err = i2s_driver_install(I2S_NUM_0, &config, 0, nullptr);
    if (err != ESP_OK) {
        Serial.printf("[MicMeter] i2s_driver_install failed: %d\n", err);
        return false;
    }

    err = i2s_set_pin(I2S_NUM_0, &pins);
    if (err != ESP_OK) {
        Serial.printf("[MicMeter] i2s_set_pin failed: %d\n", err);
        return false;
    }

    i2s_zero_dma_buffer(I2S_NUM_0);
    return true;
}

void printBar(float normalized) {
    const int width = 32;
    int filled = constrain((int)roundf(normalized * width), 0, width);
    Serial.print('[');
    for (int i = 0; i < width; i++) {
        Serial.print(i < filled ? '#' : '.');
    }
    Serial.print(']');
}

void setup() {
    Serial.begin(115200);
    delay(800);
    Serial.println();
    Serial.println(F("[MicMeter] starting"));

    Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL);
    Wire.setClock(400000);

    bool ok = initI2SMic() && initCodecForMic();
    Serial.println(ok ? F("[MicMeter] ready") : F("[MicMeter] init failed"));
}

void loop() {
    static uint32_t lastReport = 0;
    int16_t samples[SAMPLE_COUNT];
    size_t bytesRead = 0;

    esp_err_t err = i2s_read(I2S_NUM_0, samples, sizeof(samples), &bytesRead, pdMS_TO_TICKS(100));
    if (err != ESP_OK || bytesRead == 0) {
        Serial.printf("[MicMeter] i2s_read failed: %d bytes=%u\n", err, (unsigned)bytesRead);
        delay(250);
        return;
    }

    size_t count = bytesRead / sizeof(samples[0]);
    int16_t minSample = 32767;
    int16_t maxSample = -32768;
    double sum = 0.0;

    for (size_t i = 0; i < count; i++) {
        int16_t s = samples[i];
        if (s < minSample) minSample = s;
        if (s > maxSample) maxSample = s;
        sum += s;
    }

    double mean = sum / (double)count;
    double squareSum = 0.0;
    int peak = 0;

    for (size_t i = 0; i < count; i++) {
        double centered = (double)samples[i] - mean;
        squareSum += centered * centered;
        int absSample = abs((int)centered);
        if (absSample > peak) peak = absSample;
    }

    float rms = sqrt(squareSum / (double)count);
    float normalized = constrain(rms / 12000.0f, 0.0f, 1.0f);
    float dbfs = 20.0f * log10f(max(rms, 1.0f) / 32768.0f);

    uint32_t now = millis();
    if (now - lastReport >= REPORT_EVERY_MS) {
        lastReport = now;
        Serial.printf("[MicMeter] rms=%7.1f peak=%5d dbFS=%6.1f min=%6d max=%6d ",
                      rms, peak, dbfs, minSample, maxSample);
        printBar(normalized);
        Serial.println();
        if (peak == 0) {
            Serial.print(F("[MicMeter] first samples:"));
            for (size_t i = 0; i < min(count, (size_t)16); i++) {
                Serial.printf(" %d", samples[i]);
            }
            Serial.println();
        }
    }
}
