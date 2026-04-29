# ESC28P_MIC_SPEC

Small PlatformIO project for the LCDWIKI ES3C28P / ESP32-S3 board. It reads
the onboard ES8311 microphone over I2S and prints a rough volume meter to the
serial monitor.

For the reusable board pinout, codec register sequence, and integration notes,
see [ES3C28P_MIC_SPEC.md](ES3C28P_MIC_SPEC.md).

## Run

```sh
pio run
pio run -t upload
pio device monitor
```

The serial monitor runs at `115200`.

## Output

Example:

```text
[MicMeter] rms=  742.3 peak= 2150 dbFS= -32.9 min= -2101 max=  2224 [##..............................]
```

`rms` and `peak` are raw sample levels. `dbFS` is relative to 16-bit full scale,
not calibrated SPL.
