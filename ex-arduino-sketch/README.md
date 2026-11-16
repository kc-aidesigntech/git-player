# Arduino GIF player (QT Py ESP32-S3 + EYESPI)

## Hardware

- **QT Py ESP32-S3** stacked on **EYESPI BFF**
- **1.28" GC9A01A round TFT** connected by the **ribbon (FPC) cable** to the BFF

SPI goes through the ribbon. The sketch still uses the pin names `TX` and `RX` for **chip select** and **data/command** — that is how the BFF is wired to the QT Py, not a separate UART cable.

## Libraries (Arduino Library Manager)

- Adafruit GC9A01A
- Adafruit GFX Library
- AnimatedGIF (Larry Bank)

Board: **Adafruit QT Py ESP32-S3** (4MB flash / 2MB PSRAM).

## Buttons (SD mode)

Active-low push buttons to ground (internal pull-ups):

| Pin | Action |
|-----|--------|
| **A0** | Previous GIF |
| **A1** | Next GIF |

Put multiple `.gif` files in `gifs/` on the SD card. The player builds a **naturally sorted** playlist at boot (e.g. `2` before `10`; up to 96 files) and wraps around at either end. Press once per step (debounced); holding does not auto-repeat. Buttons are sampled while frames are being decoded and drawn, so short taps register, and taps made during a load are queued.

GIFs are loaded into **PSRAM** (max ~1.5 MB each). Larger files are skipped with a Serial log. Prefer **240×240** GIFs for best quality/speed.

### Rolling cache (previous / current / next)

The playing GIF and its two playlist neighbours are kept in PSRAM, so a press switches without reading the SD card. After each switch the new neighbour is read in the background, one `LOAD_CHUNK_BYTES` chunk per frame, because the SD card and the display share one SPI bus. Serial logs `Show [n] … (cached)` or `(loading from SD)` on every switch, and `In RAM: [n]` when a neighbour finishes loading.

- Pressing before a neighbour has finished loading still works; the rest of the file is read first, so that switch is slower.
- All three GIFs share the 2 MB of PSRAM with the framebuffer (about 1.9 MB usable). If a neighbour does not fit, the GIF ahead in the direction you are browsing is kept and the other loads on demand. Smaller files cache more reliably.
- The SD clock is picked at boot from `SD_SPI_SPEEDS_HZ` (20, 10, then 4 MHz): the first speed at which the card mounts and a 128 KB read test passes. Serial prints the result, e.g. `SD ok, type=2, 20 MHz`.
- `PRELOAD_MS_PER_FRAME` is how long each frame may spend on background loading when it has no idle time. Raise it to fill the cache sooner at the cost of slower playback while it fills.

### GIFs wider than 480 px are left out

AnimatedGIF cannot open a GIF whose canvas is wider than 480 px. Those files are dropped from the playlist at boot (Serial: `Skip (500 px wide, decoder max 480 — resize it)` and a count at the end of the scan). Resize them to 240 px to get them back; 240 px files also load faster, decode faster, and three of them fit in the cache more easily.

On the EYESPI BFF, A0/A1 also map to optional IRQ / Touch CS jumpers — leave or cut those jumpers if they conflict with your buttons.

## Two ways to supply the GIF (like Larry Bank / TFT_eSPI tutorials)

### A) microSD (default — `GIF_SOURCE` 0)

The **microSD slot is on the round TFT PCB** (back of the 1.28" display), not on the QT Py.

1. Format the card as **FAT32**.
2. Create folder `gifs` on the card.
3. Copy one or more **real** GIFs into `gifs/` (resize to **240×240** first — see below).
   Files must be actual GIF data (`GIF89a`), not WebP/PNG renamed to `.gif`.
4. **Eject** the card from the Mac (Finder → Eject), then insert it in the **TFT** slot.
5. Open `qtpy_s3_gc9a01a_gif/qtpy_s3_gc9a01a_gif.ino`, upload, power cycle.

On boot you get the color self-test, then the first playlist GIF loops. Use **A0** / **A1** to change tracks.

### B) Embedded in flash (no SD — `GIF_SOURCE` 1)

Same idea as the **TFT_eSPI memory** / **image2cpp** tutorials:

1. Resize your GIF to **240×240** (e.g. ezgif.com).
2. Convert to a `.h` file:
   ```bash
   chmod +x scripts/gif_to_header.sh
   ./scripts/gif_to_header.sh my.gif ex-arduino-sketch/qtpy_s3_gc9a01a_gif/my_gif.h my_gif
   ```
3. In the sketch, set `#define GIF_SOURCE 1` and `#include "my_gif.h"`, point `sample_gif` symbols at yours.

Bundled `sample_gif.h` is only **~5 frames** — fine for a test, too short for a gift loop. Buttons do nothing in flash mode (single GIF).

## If something’s wrong

| Screen | Meaning |
|--------|---------|
| **SD?** (red) | SD card not mounting — reseat card, check FAT32 |
| **No GIF** (yellow) | SD OK but no `.gif` in `/gifs/` (or card root) |
| Black / garbage | Try lowering `TFT_SPI_HZ` in the sketch |
| Serial shows `SD.begin failed` at every speed | Upload `sd_card_test/sd_card_test.ino` to isolate SD. Display can work without MISO; SD cannot. See [Adafruit 6178 pinouts](https://learn.adafruit.com/adafruit-1-28-240x240-round-tft-lcd/pinouts). |

## Different wiring?

If you are **not** using the EYESPI BFF, change `TFT_CS`, `TFT_DC`, and `SD_CS` at the top of the sketch to match your board.
