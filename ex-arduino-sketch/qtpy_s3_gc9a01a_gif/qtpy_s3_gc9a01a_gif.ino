/*
 * QT Py ESP32-S3 + EYESPI BFF + GC9A01A round TFT
 * microSD on TFT PCB (FAT32). GIFs in /gifs/*.gif
 *
 * Loads the GIF into RAM once so playback does not read SD during
 * decode (shared SPI with the display was stopping after ~4 frames).
 */

#include <SPI.h>
#include <SD.h>
#include <cstring>
#include <Adafruit_GFX.h>
#include <Adafruit_GC9A01A.h>
#include <AnimatedGIF.h>

#define TFT_CS TX
#define TFT_DC RX
#define TFT_RST -1
#define SD_CS A3

static const uint32_t TFT_SPI_HZ = 8000000;
static const uint32_t SD_SPI_HZ = 4000000;
static const size_t MAX_GIF_BYTES = 512 * 1024;

#define BOOT_COLOR_TEST true

Adafruit_GC9A01A tft(TFT_CS, TFT_DC, TFT_RST);
AnimatedGIF gif;
static uint16_t lineBuf[GC9A01A_TFTWIDTH];
static char activeGifPath[64];

static uint8_t *gifData = nullptr;
static size_t gifDataLen = 0;
static bool gifDecoderReady = false;

static int gifSrcW = 0;
static int gifSrcH = 0;
static int gifDrawW = 0;
static int gifDrawH = 0;
static int gifOffX = 0;
static int gifOffY = 0;

static void busIdle() {
  digitalWrite(TFT_CS, HIGH);
  digitalWrite(SD_CS, HIGH);
}

static void computeGifLayout(int srcW, int srcH) {
  gifSrcW = srcW;
  gifSrcH = srcH;

  float scaleW = (float)GC9A01A_TFTWIDTH / (float)srcW;
  float scaleH = (float)GC9A01A_TFTHEIGHT / (float)srcH;
  float scale = scaleW < scaleH ? scaleW : scaleH;

  gifDrawW = (int)((float)srcW * scale);
  gifDrawH = (int)((float)srcH * scale);
  if (gifDrawW < 1) gifDrawW = 1;
  if (gifDrawH < 1) gifDrawH = 1;

  gifOffX = (GC9A01A_TFTWIDTH - gifDrawW) / 2;
  gifOffY = (GC9A01A_TFTHEIGHT - gifDrawH) / 2;

  Serial.printf("GIF canvas %dx%d -> %dx%d at (%d,%d) scale=%.3f\n", srcW, srcH,
                gifDrawW, gifDrawH, gifOffX, gifOffY, scale);
}

static void displaySelfTest() {
  const uint16_t colors[] = {GC9A01A_RED, GC9A01A_GREEN, GC9A01A_BLUE, GC9A01A_WHITE};
  for (uint16_t c : colors) {
    tft.fillScreen(c);
    delay(700);
  }
}

static void splash(const char *msg, uint16_t color) {
  tft.fillScreen(GC9A01A_BLACK);
  tft.setTextColor(color);
  tft.setTextSize(2);
  tft.setCursor(12, 108);
  tft.print(msg);
}

static void drawScaledRun(int destX, int destY, int destW, uint8_t *s, uint16_t *pal,
                          int srcW, bool hasTransparency, uint8_t transparent) {
  if (destY < 0 || destY >= GC9A01A_TFTHEIGHT || destW <= 0) return;
  if (destX >= GC9A01A_TFTWIDTH) return;
  if (destX + destW > GC9A01A_TFTWIDTH) destW = GC9A01A_TFTWIDTH - destX;
  if (destW <= 0) return;

  if (!hasTransparency) {
    for (int j = 0; j < destW; j++) {
      int si = (j * srcW) / destW;
      lineBuf[j] = pal[s[si]];
    }
    tft.setAddrWindow(destX, destY, destW, 1);
    tft.writePixels(lineBuf, destW, false, false);
    return;
  }

  int j = 0;
  while (j < destW) {
    while (j < destW) {
      int si = (j * srcW) / destW;
      if (s[si] != transparent) break;
      j++;
    }
    int runStart = j;
    while (j < destW) {
      int si = (j * srcW) / destW;
      if (s[si] == transparent) break;
      lineBuf[j - runStart] = pal[s[si]];
      j++;
    }
    int runLen = j - runStart;
    if (runLen > 0) {
      tft.setAddrWindow(destX + runStart, destY, runLen, 1);
      tft.writePixels(lineBuf, runLen, false, false);
    }
  }
}

static void GIFDraw(GIFDRAW *pDraw) {
  if (gifSrcW <= 0 || gifSrcH <= 0) return;

  int srcY = pDraw->iY + pDraw->y;
  int srcX = pDraw->iX;
  int srcRunW = pDraw->iWidth;
  if (srcRunW <= 0) return;

  int destY = gifOffY + (srcY * gifDrawH) / gifSrcH;
  int destX0 = gifOffX + (srcX * gifDrawW) / gifSrcW;
  int destW = (srcRunW * gifDrawW) / gifSrcW;
  if (destW < 1) destW = 1;

  drawScaledRun(destX0, destY, destW, pDraw->pPixels, (uint16_t *)pDraw->pPalette,
                srcRunW, pDraw->ucHasTransparency, pDraw->ucTransparent);
}

static bool mountSD() {
  busIdle();
  SD.end();
  delay(20);
  if (SD.begin(SD_CS, SPI, SD_SPI_HZ)) {
    Serial.printf("SD ok, type=%u\n", SD.cardType());
    return true;
  }
  Serial.println("SD.begin failed");
  return false;
}

static bool endsWithGif(const char *name) {
  size_t n = strlen(name);
  if (n < 4) return false;
  const char *ext = name + n - 4;
  return (ext[0] == '.') && (ext[1] == 'g' || ext[1] == 'G') &&
         (ext[2] == 'i' || ext[2] == 'I') && (ext[3] == 'f' || ext[3] == 'F');
}

static bool isMacJunk(const char *name) {
  return name[0] == '.' || (name[0] == '_' && name[1] == '.');
}

static bool scanDirForGif(const char *dirPath, char *out, size_t outLen) {
  File dir = SD.open(dirPath);
  if (!dir || !dir.isDirectory()) {
    if (dir) dir.close();
    return false;
  }
  while (true) {
    File entry = dir.openNextFile();
    if (!entry) break;
    const char *name = entry.name();
    if (!isMacJunk(name) && !entry.isDirectory() && endsWithGif(name)) {
      if (strcmp(dirPath, "/") == 0) {
        snprintf(out, outLen, "/%s", name);
      } else {
        snprintf(out, outLen, "%s/%s", dirPath, name);
      }
      entry.close();
      dir.close();
      return true;
    }
    entry.close();
  }
  dir.close();
  return false;
}

static bool findGifOnCard(char *out, size_t outLen) {
  static const char *candidates[] = {"/gifs/sample.gif", "/sample.gif"};
  for (const char *p : candidates) {
    if (SD.exists(p)) {
      strncpy(out, p, outLen - 1);
      out[outLen - 1] = '\0';
      return true;
    }
  }
  if (scanDirForGif("/gifs", out, outLen)) return true;
  if (scanDirForGif("/", out, outLen)) return true;
  return false;
}

static void freeGifRam() {
  if (gifData) {
    free(gifData);
    gifData = nullptr;
  }
  gifDataLen = 0;
  if (gifDecoderReady) {
    gif.close();
    gifDecoderReady = false;
  }
}

static bool loadGifIntoRam(const char *path) {
  freeGifRam();
  busIdle();

  File f = SD.open(path);
  if (!f) {
    Serial.printf("SD.open failed: %s\n", path);
    return false;
  }

  gifDataLen = f.size();
  if (gifDataLen == 0 || gifDataLen > MAX_GIF_BYTES) {
    Serial.printf("GIF size bad: %u\n", (unsigned)gifDataLen);
    f.close();
    return false;
  }

  gifData = (uint8_t *)malloc(gifDataLen);
  if (!gifData) {
    Serial.println("malloc failed for GIF");
    f.close();
    return false;
  }

  size_t got = f.read(gifData, gifDataLen);
  f.close();
  busIdle();

  if (got != gifDataLen) {
    Serial.printf("Short read %u / %u\n", (unsigned)got, (unsigned)gifDataLen);
    freeGifRam();
    return false;
  }

  Serial.printf("Loaded %s into RAM (%u bytes)\n", path, (unsigned)gifDataLen);
  return true;
}

static bool openGifDecoder() {
  if (!gifData || gifDataLen == 0) return false;

  if (gifDecoderReady) gif.close();

  if (!gif.open(gifData, (int)gifDataLen, GIFDraw)) {
    Serial.println("gif.open(RAM) failed");
    return false;
  }

  int cw = gif.getCanvasWidth();
  int ch = gif.getCanvasHeight();
  if (cw <= 0 || ch <= 0) {
    Serial.printf("Bad canvas %dx%d\n", cw, ch);
    gif.close();
    return false;
  }

  computeGifLayout(cw, ch);
  gifDecoderReady = true;
  return true;
}

static int playOnePass() {
  tft.fillScreen(GC9A01A_BLACK);
  int frames = 0;
  while (gif.playFrame(true, nullptr)) {
    frames++;
  }
  return frames;
}

void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.println("gif-player boot");

  pinMode(TFT_CS, OUTPUT);
  pinMode(SD_CS, OUTPUT);
  busIdle();

#if defined(ARDUINO_ADAFRUIT_QTPY_ESP32S3) || defined(ARDUINO_ADAFRUIT_QTPY_ESP32S3_NOPSRAM)
  SPI.begin(SCK, MISO, MOSI);
#else
  SPI.begin();
#endif

  delay(150);

  if (!mountSD()) {
    tft.begin(TFT_SPI_HZ);
    tft.setRotation(0);
    splash("SD?", GC9A01A_RED);
    while (!mountSD()) delay(1500);
  }

  tft.begin(TFT_SPI_HZ);
  tft.setRotation(0);

#if BOOT_COLOR_TEST
  displaySelfTest();
#endif

  gif.begin(LITTLE_ENDIAN_PIXELS);

  if (!findGifOnCard(activeGifPath, sizeof(activeGifPath))) {
    splash("No GIF", GC9A01A_YELLOW);
    Serial.println("Put a .gif in /gifs/ on the FAT32 card");
    return;
  }

  if (!loadGifIntoRam(activeGifPath) || !openGifDecoder()) {
    splash("Bad GIF", GC9A01A_MAGENTA);
    return;
  }

  Serial.printf("Using %s (loop count meta=%d)\n", activeGifPath, gif.getLoopCount());
}

void loop() {
  if (!gifDecoderReady) {
    splash("No GIF", GC9A01A_YELLOW);
    delay(2000);
    return;
  }

  int frames = playOnePass();
  Serial.printf("Played %d frames\n", frames);

  gif.reset();
}
