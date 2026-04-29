# ES3C28P Onboard Microphone Spec

This note captures the working microphone configuration for the LCDWIKI
ES3C28P / ESP32-S3 board. The onboard mic is not connected directly to an ESP32
ADC pin. It feeds an ES8311 mono audio codec, which is configured over I2C and
streams samples to the ESP32 over I2S.

## Hardware

Board: LCDWIKI ES3C28P / ES3N28P 2.8 inch ESP32-S3 display module

Codec: ES8311 mono audio codec

Microphone path: onboard MEMS microphone -> ES8311 analog mic input -> ES8311
ADC -> I2S data output

I2C codec address: `0x18`

## Pin Map

Use these ESP32-S3 GPIOs for the ES8311 on the ES3C28P:

| Signal | ESP32-S3 GPIO | ES8311 / schematic net | Direction |
| --- | ---: | --- | --- |
| I2C SDA | `GPIO16` | `AU_SDA` | ESP32 <-> ES8311 |
| I2C SCL | `GPIO15` | `AU_SCL` | ESP32 -> ES8311 |
| I2S MCLK | `GPIO4` | `I2S_MCK` / `MCLK` | ESP32 -> ES8311 |
| I2S BCLK | `GPIO5` | `I2S_SCK` / `SCLK` | ESP32 -> ES8311 |
| I2S data in | `GPIO6` | `I2S_DO` / `ASDOUT` | ES8311 -> ESP32 |
| I2S LRCK / WS | `GPIO7` | `I2S_LRC` / `LRCK` | ESP32 -> ES8311 |
| I2S data out | `GPIO8` | `I2S_DI` / `DSDIN` | ESP32 -> ES8311 |

For microphone capture, the important data pin is `GPIO6`. `GPIO8` is the DAC
input path for playback and will read as an idle/stuck stream if used as the
mic input.

## Audio Format

Working capture settings:

| Setting | Value |
| --- | --- |
| Sample rate | `16000` Hz |
| Sample width | signed `int16_t`, 16-bit |
| I2S mode | standard Philips I2S |
| Channel format | left channel only |
| MCLK | `4096000` Hz, `256 * sample_rate` |
| BCLK source | ESP32 as I2S master |
| Codec role | ES8311 as I2S slave |

The current meter project installs Arduino-ESP32's legacy I2S driver with:

```cpp
i2s_config_t config = {
    .mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_RX),
    .sample_rate = 16000,
    .bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT,
    .channel_format = I2S_CHANNEL_FMT_ONLY_LEFT,
    .communication_format = I2S_COMM_FORMAT_STAND_I2S,
    .intr_alloc_flags = ESP_INTR_FLAG_LEVEL1,
    .dma_buf_count = 4,
    .dma_buf_len = 128,
    .use_apll = false,
    .tx_desc_auto_clear = false,
    .fixed_mclk = 16000 * 256
};
```

And this pin config:

```cpp
i2s_pin_config_t pins = {
    .mck_io_num = 4,
    .bck_io_num = 5,
    .ws_io_num = 7,
    .data_out_num = I2S_PIN_NO_CHANGE,
    .data_in_num = 6
};
```

## ES8311 Register Setup

The ES8311 must be initialized after I2S is installed so MCLK/BCLK/LRCK are
already present.

Working 16 kHz microphone register sequence:

| Register | Value | Purpose |
| --- | ---: | --- |
| `0x00` | `0x1F` | Reset |
| `0x00` | `0x00` | Leave reset, before configuration |
| `0x01` | `0x3F` | Enable codec clocks, use MCLK pin |
| `0x02` | `0x08` | Clock pre-divider/multiplier for 4.096 MHz MCLK |
| `0x03` | `0x10` | ADC oversampling |
| `0x04` | `0x10` | DAC oversampling |
| `0x05` | `0x00` | ADC/DAC dividers |
| `0x06` | `0x03` | BCLK divider |
| `0x07` | `0x00` | LRCK divider high bits |
| `0x08` | `0xFF` | LRCK divider low byte |
| `0x09` | `0x0C` | 16-bit I2S DAC input format |
| `0x0A` | `0x0C` | 16-bit I2S ADC output format |
| `0x0B` | `0x00` | System path setup |
| `0x0C` | `0x00` | System path setup |
| `0x0D` | `0x01` | Power up analog blocks |
| `0x0E` | `0x02` | Enable PGA and ADC modulator |
| `0x12` | `0x00` | DAC/system power setup |
| `0x13` | `0x10` | Output/system setup |
| `0x14` | `0x1A` | Analog mic input, max PGA gain |
| `0x15` | `0x00` | ADC setup |
| `0x16` | `0x24` | ADC gain scale |
| `0x17` | `0xC8` | ADC digital volume |
| `0x1B` | `0x0A` | ADC HPF stage 1 |
| `0x1C` | `0x6A` | ADC EQ bypass, DC offset cancellation |
| `0x31` | `0x60` | Mute DAC path; ADC capture stays enabled |
| `0x37` | `0x08` | DAC EQ bypass |
| `0x00` | `0x80` | Start codec state machine |

Expected readbacks from the working project:

```text
ES8311 chip ID: 0x83
ES8311 clk regs: 01=3F 02=08 03=10 06=03 07=00 08=FF
ES8311 adc regs: 0A=0C 0D=02 0E=02 14=1A 16=24 17=C8
```

Note that register `0x0D` may read back as `0x02` after startup even though the
init writes `0x01`; the state machine can update power-state bits.

## Startup Order

1. Start serial logging, if needed.
2. Start I2C on `SDA=16`, `SCL=15`.
3. Install and pin the I2S RX driver.
4. Initialize the ES8311 over I2C.
5. Read signed 16-bit samples from I2S.

This order matters because the codec clock setup expects the I2S clocks to be
running when the codec state machine starts.

## Minimal Capture Loop

```cpp
int16_t samples[512];
size_t bytesRead = 0;

esp_err_t err = i2s_read(
    I2S_NUM_0,
    samples,
    sizeof(samples),
    &bytesRead,
    pdMS_TO_TICKS(100)
);

if (err == ESP_OK && bytesRead > 0) {
    size_t sampleCount = bytesRead / sizeof(samples[0]);
    // samples[0..sampleCount - 1] contains signed PCM audio.
}
```

For a volume meter, subtract the block mean before computing peak/RMS. This
removes any small DC offset from the codec path.

## Troubleshooting

If samples are stuck at `-1`, `0`, or another constant value:

- Confirm `data_in_num` is `GPIO6`, not `GPIO8`.
- Confirm the ES8311 responds at I2C address `0x18`.
- Confirm I2S is started before writing the final `0x00 = 0x80` codec start.
- Confirm MCLK is enabled and fixed to `sample_rate * 256`.
- Print the ES8311 register readbacks above and compare them to the expected
  values.

If the signal is present but very low:

- Make noise close to the physical mic opening; idle room noise is only a few
  raw counts in the current test.
- Increase ADC digital volume above `0xC8`, or adjust register `0x14` PGA gain,
  after checking for clipping.
- Compute RMS after mean-centering the block.

## References

- LCDWIKI ES3C28P schematic: `2.8inch_ESP32-S3_Display_Schematic.pdf`
- ES8311 user guide / register reference
