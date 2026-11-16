// QT Py ESP32-S3 + EYESPI BFF + GC9A01A round TFT
// Larry Bank AnimatedGIF (same library as the TFT_eSPI memory tutorials).
// GIF_SOURCE_SD:    FAT32 card in TFT slot, .gif files under gifs/  (A0=prev, A1=next)
// GIF_SOURCE_FLASH: baked-in sample_gif.h (no SD; like image2cpp / flash examples)

#include <SPI.h>
#include <SD.h>
#include <cstring>
#include <cctype>
#include <Adafruit_GFX.h>
#include <Adafruit_GC9A01A.h>
#include <AnimatedGIF.h>
#if defined(ESP32)
#include <esp_heap_caps.h>
#endif

// 0 = microSD   1 = embedded header (see sample_gif.h + scripts/gif_to_header.sh)
#ifndef GIF_SOURCE
#define GIF_SOURCE 0
#endif
#define GIF_SOURCE_SD 0
#define GIF_SOURCE_FLASH 1

#if GIF_SOURCE == GIF_SOURCE_FLASH
#include "sample_gif.h"
#endif

#define TFT_CS TX
#define TFT_DC RX
#define TFT_RST -1
#define SD_CS A3

#define BTN_PREV A0
#define BTN_NEXT A1
// A level must hold this long to count, which filters contact bounce.
#define BTN_STABLE_MS 12

static const uint32_t TFT_SPI_HZ = 8000000;
// SD clocks to try, fastest first. mountSD() keeps the first one at which the
// card both mounts and reads back cleanly (the driver CRC-checks every block).
static const uint32_t SD_SPI_SPEEDS_HZ[] = {20000000, 10000000, 4000000};
static const size_t SD_READ_TEST_BYTES = 128 * 1024;
// Prefer PSRAM for GIF bytes (QT Py S3 has 2MB). Leave headroom for the FB.
static const size_t MAX_GIF_BYTES = 1536 * 1024;

static const size_t PLAYLIST_MAX = 96;
static const size_t PLAYLIST_PATH_LEN = 96;

#define BOOT_COLOR_TEST true

Adafruit_GC9A01A tft(TFT_CS, TFT_DC, TFT_RST);
AnimatedGIF gif;

static char playlist[PLAYLIST_MAX][PLAYLIST_PATH_LEN];
static size_t playlistCount = 0;
static size_t playlistIndex = 0;
static size_t skippedTooWide = 0;  // files left out because the decoder cannot open them

// Rolling cache: the playing GIF plus its previous and next playlist neighbours
// are held in RAM so a button press can switch without touching the SD card.
// Neighbours are read in the background, one chunk at a time between frames,
// because the SD card and the display share one SPI bus.
static const size_t CACHE_SLOTS = 3;
// SD bytes read per step (about 7 ms on the bus at 20 MHz, 35 ms at 4 MHz).
static const size_t LOAD_CHUNK_BYTES = 16 * 1024;
// Time each frame may give to background loading even when the frame has no
// idle time left. Higher fills the cache sooner but slows playback until it is
// full. At least one chunk per frame is always read.
static const unsigned long PRELOAD_MS_PER_FRAME = 25;

struct GifSlot {
  int index = -1;           // playlist index, -1 = free
  uint8_t *data = nullptr;
  size_t len = 0;           // file size
  size_t loaded = 0;        // bytes read so far; == len once playable
  bool failed = false;      // could not be cached; not retried while it stays in the window
};

static GifSlot slots[CACHE_SLOTS];
static GifSlot *loadingSlot = nullptr;  // the one slot with a read in flight
static File loadingFile;
static int travelDir = 1;               // last switch direction; that neighbour loads first
static unsigned long lastChunkMs = 0;   // measured cost of one background chunk

static const int LOAD_OK = 0;
static const int LOAD_FAILED = 2;       // distinct from the +1 / -1 button deltas

static uint16_t *fb = nullptr;
static const size_t FB_PIXELS =
    (size_t)GC9A01A_TFTWIDTH * (size_t)GC9A01A_TFTHEIGHT;

static uint8_t *gifData = nullptr;
static size_t gifDataLen = 0;
static bool gifDecoderReady = false;

static int gifSrcW = 0;
static int gifSrcH = 0;
static int gifDrawW = 0;
static int gifDrawH = 0;
static int gifOffX = 0;
static int gifOffY = 0;
static int lastScaledY = -1;

// True while the panel may still show pixels outside the current GIF rect: the
// boot color test, splash text, or a previous GIF with a different footprint.
static bool panelStale = true;

// Buttons are sampled from inside the decode and blit loops as well as between
// frames, so a tap shorter than one frame (150 ms and up) is not missed.
struct Button {
  uint8_t pin = 0;
  bool raw = false;              // level at the last sample (true = down)
  bool stable = false;           // debounced level
  unsigned long rawSinceMs = 0;  // when `raw` last changed
  uint8_t presses = 0;           // debounced presses not yet acted on
};

static Button btnPrev;
static Button btnNext;

static void busIdle() {
  digitalWrite(TFT_CS, HIGH);
  digitalWrite(SD_CS, HIGH);
}

static void sampleButton(Button &b, unsigned long now) {
  const bool raw = digitalRead(b.pin) == LOW;
  if (raw != b.raw) {
    b.raw = raw;
    b.rawSinceMs = now;
  }
  if (b.raw == b.stable || (now - b.rawSinceMs) < BTN_STABLE_MS) return;
  b.stable = b.raw;
  if (b.stable && b.presses < 255) b.presses++;
}

// Two pin reads; cheap enough to call once per decoded or blitted row.
static void sampleButtons() {
  const unsigned long now = millis();
  sampleButton(btnPrev, now);
  sampleButton(btnNext, now);
}

static void computeGifLayout(int srcW, int srcH) {
  gifSrcW = srcW;
  gifSrcH = srcH;

  float scaleW = (float)GC9A01A_TFTWIDTH / (float)srcW;
  float scaleH = (float)GC9A01A_TFTHEIGHT / (float)srcH;
  float scale = scaleW < scaleH ? scaleW : scaleH;

  const int prevDrawW = gifDrawW;
  const int prevDrawH = gifDrawH;

  gifDrawW = (int)((float)srcW * scale);
  gifDrawH = (int)((float)srcH * scale);
  if (gifDrawW < 1) gifDrawW = 1;
  if (gifDrawH < 1) gifDrawH = 1;

  gifOffX = (GC9A01A_TFTWIDTH - gifDrawW) / 2;
  gifOffY = (GC9A01A_TFTHEIGHT - gifDrawH) / 2;

  // A different footprint leaves the old GIF visible around the new one.
  if (gifDrawW != prevDrawW || gifDrawH != prevDrawH) panelStale = true;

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
  panelStale = true;
  tft.fillScreen(GC9A01A_BLACK);
  tft.setTextColor(color);
  tft.setTextSize(2);
  tft.setCursor(12, 108);
  tft.print(msg);
}

static bool initFramebuffer() {
  if (fb) return true;
#if defined(ESP32)
  fb = (uint16_t *)heap_caps_malloc(FB_PIXELS * sizeof(uint16_t), MALLOC_CAP_SPIRAM);
#endif
  if (!fb) fb = (uint16_t *)malloc(FB_PIXELS * sizeof(uint16_t));
  if (!fb) {
    Serial.println("Framebuffer alloc failed");
    return false;
  }
  memset(fb, 0, FB_PIXELS * sizeof(uint16_t));
  return true;
}

static void fbClear(uint16_t color) {
  if (!fb) return;
  for (size_t i = 0; i < FB_PIXELS; i++) fb[i] = color;
}

static void fbPutPixel(int x, int y, uint16_t color) {
  if (!fb) return;
  if (x < 0 || x >= GC9A01A_TFTWIDTH || y < 0 || y >= GC9A01A_TFTHEIGHT) return;
  fb[y * GC9A01A_TFTWIDTH + x] = color;
}

static void fbClearFrameRect(GIFDRAW *pDraw, uint16_t bgColor) {
  if (!fb) return;
  int x0 = gifOffX + (pDraw->iX * gifDrawW) / gifSrcW;
  int y0 = gifOffY + (pDraw->iY * gifDrawH) / gifSrcH;
  int w = (pDraw->iWidth * gifDrawW) / gifSrcW;
  int h = (pDraw->iHeight * gifDrawH) / gifSrcH;
  if (w < 1) w = 1;
  if (h < 1) h = 1;
  for (int y = y0; y < y0 + h; y++) {
    for (int x = x0; x < x0 + w; x++) {
      fbPutPixel(x, y, bgColor);
    }
  }
}

static void fbCopyRow(int fromY, int toY) {
  if (!fb || fromY < 0 || toY < 0 || fromY >= GC9A01A_TFTHEIGHT || toY >= GC9A01A_TFTHEIGHT) {
    return;
  }
  memcpy(&fb[toY * GC9A01A_TFTWIDTH], &fb[fromY * GC9A01A_TFTWIDTH],
         GC9A01A_TFTWIDTH * sizeof(uint16_t));
}

static void flushFramebuffer() {
  if (!fb) return;
  tft.startWrite();
  if (panelStale) {
    // The framebuffer is black outside the GIF rect, so one full-screen sweep
    // blanks the leftovers and draws the new frame together, with no black flash.
    // Sent in bands only so the buttons can be sampled along the way.
    const int bandRows = 16;
    for (int y = 0; y < GC9A01A_TFTHEIGHT; y += bandRows) {
      tft.setAddrWindow(0, y, GC9A01A_TFTWIDTH, bandRows);
      tft.writePixels(&fb[y * GC9A01A_TFTWIDTH], (uint32_t)GC9A01A_TFTWIDTH * bandRows, false,
                      false);
      sampleButtons();
    }
    panelStale = false;
  } else {
    for (int y = gifOffY; y < gifOffY + gifDrawH; y++) {
      tft.setAddrWindow(gifOffX, y, gifDrawW, 1);
      tft.writePixels(&fb[y * GC9A01A_TFTWIDTH + gifOffX], gifDrawW, false, false);
      sampleButtons();
    }
  }
  tft.endWrite();
}

static void drawScaledRun(int destX, int destY, int destW, uint8_t *s, uint16_t *pal,
                          int srcW, bool hasTransparency, uint8_t transparent) {
  if (destY < 0 || destY >= GC9A01A_TFTHEIGHT || destW <= 0) return;
  if (destX >= GC9A01A_TFTWIDTH) return;
  if (destX + destW > GC9A01A_TFTWIDTH) destW = GC9A01A_TFTWIDTH - destX;
  if (destW <= 0) return;

  for (int j = 0; j < destW; j++) {
    int si = (j * srcW) / destW;
    if (hasTransparency && s[si] == transparent) continue;
    fbPutPixel(destX + j, destY, pal[s[si]]);
  }
}

static void GIFDraw(GIFDRAW *pDraw) {
  if (gifSrcW <= 0 || gifSrcH <= 0 || !fb) return;
  sampleButtons();

  uint16_t *pal = (uint16_t *)pDraw->pPalette;

  if (pDraw->y == 0) {
    lastScaledY = -1;
    if (pDraw->ucDisposalMethod == 2) {
      fbClearFrameRect(pDraw, pal[pDraw->ucBackground]);
    }
    if (pDraw->ucDisposalMethod == 2 || pDraw->ucDisposalMethod == 3) {
      uint8_t *s = pDraw->pPixels;
      for (int x = 0; x < pDraw->iWidth; x++) {
        if (s[x] == pDraw->ucTransparent) s[x] = pDraw->ucBackground;
      }
      pDraw->ucHasTransparency = 0;
    }
  }

  int srcY = pDraw->iY + pDraw->y;
  int srcX = pDraw->iX;
  int srcRunW = pDraw->iWidth;
  if (srcRunW <= 0) return;

  int destY = gifOffY + (srcY * gifDrawH) / gifSrcH;
  int destX0 = gifOffX + (srcX * gifDrawW) / gifSrcW;
  int destW = (srcRunW * gifDrawW) / gifSrcW;
  if (destW < 1) destW = 1;

  if (lastScaledY >= 0 && destY > lastScaledY + 1) {
    for (int y = lastScaledY + 1; y < destY; y++) {
      fbCopyRow(lastScaledY, y);
    }
  }

  drawScaledRun(destX0, destY, destW, pDraw->pPixels, pal, srcRunW,
                pDraw->ucHasTransparency, pDraw->ucTransparent);
  lastScaledY = destY;

  if (pDraw->y == pDraw->iHeight - 1 && lastScaledY >= 0) {
    // Stop at this frame's own bottom edge; partial frames must not smear their
    // last row down over the rest of the canvas.
    const int bottom =
        gifOffY + ((pDraw->iY + pDraw->iHeight) * gifDrawH) / gifSrcH - 1;
    for (int y = lastScaledY + 1; y <= bottom; y++) {
      fbCopyRow(lastScaledY, y);
    }
  }
}

// Reads the start of the first file on the card to prove the bus is clean at the
// current clock. A card with nothing to read passes; the playlist scan reports it.
static bool sdReadsCleanly() {
  static uint8_t buf[2048];
  const char *dirs[] = {"/gifs", "/"};
  for (const char *dirPath : dirs) {
    File dir = SD.open(dirPath);
    if (!dir || !dir.isDirectory()) {
      if (dir) dir.close();
      continue;
    }
    for (File entry = dir.openNextFile(); entry; entry = dir.openNextFile()) {
      if (entry.isDirectory() || entry.size() == 0) {
        entry.close();
        continue;
      }
      size_t want = entry.size();
      if (want > SD_READ_TEST_BYTES) want = SD_READ_TEST_BYTES;
      size_t got = 0;
      while (got < want) {
        size_t step = want - got;
        if (step > sizeof(buf)) step = sizeof(buf);
        size_t n = entry.read(buf, step);
        if (n == 0) break;
        got += n;
      }
      entry.close();
      dir.close();
      busIdle();
      return got == want;
    }
    dir.close();
  }
  return true;
}

static bool mountSD() {
  for (uint32_t hz : SD_SPI_SPEEDS_HZ) {
    busIdle();
    SD.end();
    delay(20);
    if (!SD.begin(SD_CS, SPI, hz)) continue;
    if (!sdReadsCleanly()) {
      Serial.printf("SD read errors at %u MHz, trying slower\n", (unsigned)(hz / 1000000));
      continue;
    }
    Serial.printf("SD ok, type=%u, %u MHz\n", SD.cardType(), (unsigned)(hz / 1000000));
    return true;
  }
  SD.end();
  Serial.println("SD.begin failed");
  return false;
}

static const char *baseName(const char *path) {
  const char *slash = strrchr(path, '/');
  return slash ? slash + 1 : path;
}

static bool endsWithGif(const char *name) {
  name = baseName(name);
  size_t n = strlen(name);
  if (n < 4) return false;
  const char *ext = name + n - 4;
  return (ext[0] == '.') && (ext[1] == 'g' || ext[1] == 'G') &&
         (ext[2] == 'i' || ext[2] == 'I') && (ext[3] == 'f' || ext[3] == 'F');
}

static bool isMacJunk(const char *name) {
  name = baseName(name);
  return name[0] == '.' || (name[0] == '_' && name[1] == '.');
}

// True GIF starts with GIF87a or GIF89a — not WebP/PNG renamed to .gif. Also
// reports the file size and canvas width from the header.
static bool fileLooksLikeGif(const char *path, size_t *outSize, int *outCanvasW) {
  File f = SD.open(path);
  if (!f) return false;
  size_t sz = f.size();
  uint8_t header[10] = {0};
  size_t n = f.read(header, sizeof(header));
  f.close();
  *outSize = sz;
  *outCanvasW = header[6] | (header[7] << 8);
  if (n < sizeof(header)) return false;
  return (memcmp(header, "GIF87a", 6) == 0 || memcmp(header, "GIF89a", 6) == 0);
}

// Natural sort: "2 - x.gif" before "10 - y.gif" (numeric runs compared as numbers).
static int natcasecmp(const char *a, const char *b) {
  a = baseName(a);
  b = baseName(b);
  while (*a && *b) {
    if (isdigit((unsigned char)*a) && isdigit((unsigned char)*b)) {
      while (*a == '0') a++;
      while (*b == '0') b++;
      const char *sa = a;
      const char *sb = b;
      while (isdigit((unsigned char)*a)) a++;
      while (isdigit((unsigned char)*b)) b++;
      size_t la = (size_t)(a - sa);
      size_t lb = (size_t)(b - sb);
      if (la != lb) return (la < lb) ? -1 : 1;
      int cmp = strncmp(sa, sb, la);
      if (cmp != 0) return cmp;
    } else {
      int ca = tolower((unsigned char)*a++);
      int cb = tolower((unsigned char)*b++);
      if (ca != cb) return (ca < cb) ? -1 : 1;
    }
  }
  if (*a) return 1;
  if (*b) return -1;
  return 0;
}

static void sortPlaylist() {
  for (size_t i = 0; i + 1 < playlistCount; i++) {
    for (size_t j = i + 1; j < playlistCount; j++) {
      if (natcasecmp(playlist[i], playlist[j]) > 0) {
        char tmp[PLAYLIST_PATH_LEN];
        strncpy(tmp, playlist[i], PLAYLIST_PATH_LEN - 1);
        tmp[PLAYLIST_PATH_LEN - 1] = '\0';
        strncpy(playlist[i], playlist[j], PLAYLIST_PATH_LEN - 1);
        playlist[i][PLAYLIST_PATH_LEN - 1] = '\0';
        strncpy(playlist[j], tmp, PLAYLIST_PATH_LEN - 1);
        playlist[j][PLAYLIST_PATH_LEN - 1] = '\0';
      }
    }
  }
}

static void appendPlaylistEntry(const char *dirPath, const char *name) {
  if (playlistCount >= PLAYLIST_MAX) return;
  name = baseName(name);
  char *out = playlist[playlistCount];
  if (strcmp(dirPath, "/") == 0) {
    snprintf(out, PLAYLIST_PATH_LEN, "/%s", name);
  } else {
    snprintf(out, PLAYLIST_PATH_LEN, "%s/%s", dirPath, name);
  }
  size_t sz = 0;
  int canvasW = 0;
  if (!fileLooksLikeGif(out, &sz, &canvasW)) {
    Serial.printf("Skip (not a real GIF): %s\n", out);
    return;
  }
  if (sz == 0 || sz > MAX_GIF_BYTES) {
    Serial.printf("Skip (too large %u KB, max %u KB): %s\n", (unsigned)(sz / 1024),
                  (unsigned)(MAX_GIF_BYTES / 1024), out);
    return;
  }
  // AnimatedGIF refuses wider canvases. Catching that here costs 10 bytes of SD
  // reading; finding out at play time costs the whole file.
  if (canvasW < 1 || canvasW > MAX_WIDTH) {
    Serial.printf("Skip (%d px wide, decoder max %d — resize it): %s\n", canvasW, MAX_WIDTH, out);
    skippedTooWide++;
    return;
  }
  playlistCount++;
}

static void scanDirIntoPlaylist(const char *dirPath) {
  File dir = SD.open(dirPath);
  if (!dir || !dir.isDirectory()) {
    Serial.printf("Cannot open dir: %s\n", dirPath);
    if (dir) dir.close();
    return;
  }
  while (playlistCount < PLAYLIST_MAX) {
    File entry = dir.openNextFile();
    if (!entry) break;
    const char *name = entry.name();
    bool isDir = entry.isDirectory();
    Serial.printf("  entry: %s%s\n", name, isDir ? "/" : "");
    if (!isMacJunk(name) && !isDir && endsWithGif(name)) {
      appendPlaylistEntry(dirPath, name);
    }
    entry.close();
  }
  dir.close();
}

static bool buildPlaylist() {
  playlistCount = 0;
  playlistIndex = 0;
  skippedTooWide = 0;
  Serial.println("Scanning /gifs ...");
  scanDirIntoPlaylist("/gifs");
  if (playlistCount == 0) {
    Serial.println("Scanning / ...");
    scanDirIntoPlaylist("/");
  }
  sortPlaylist();

  Serial.printf("Playlist (%u):\n", (unsigned)playlistCount);
  for (size_t i = 0; i < playlistCount; i++) {
    Serial.printf("  [%u] %s\n", (unsigned)i, playlist[i]);
  }
  if (skippedTooWide > 0) {
    Serial.printf("%u GIF(s) left out: wider than %d px. Resize them to 240 px to play them.\n",
                  (unsigned)skippedTooWide, MAX_WIDTH);
  }
  return playlistCount > 0;
}

static void initButtons() {
  btnPrev.pin = BTN_PREV;
  btnNext.pin = BTN_NEXT;
  pinMode(BTN_PREV, INPUT_PULLUP);
  pinMode(BTN_NEXT, INPUT_PULLUP);
}

// Returns -1 (prev / A0), +1 (next / A1), or 0. One result per debounced press;
// presses made while the player was busy are queued, not lost.
static int readButtonDelta() {
  sampleButtons();
  if (btnNext.presses > 0) {
    btnNext.presses--;
    return 1;
  }
  if (btnPrev.presses > 0) {
    btnPrev.presses--;
    return -1;
  }
  return 0;
}

static uint8_t *allocPsram(size_t nbytes) {
#if defined(ESP32)
  return (uint8_t *)heap_caps_malloc(nbytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
  (void)nbytes;
  return nullptr;
#endif
}

static bool openGifDecoder() {
  if (!gifData || gifDataLen == 0) return false;

  if (gifDecoderReady) gif.close();

  bool opened = false;
#if GIF_SOURCE == GIF_SOURCE_FLASH
  opened = gif.openFLASH(gifData, (int)gifDataLen, GIFDraw);
#else
  opened = gif.open(gifData, (int)gifDataLen, GIFDraw);
#endif
  if (!opened) {
    Serial.println("gif.open failed");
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

static int wrapIndex(int i) {
  const int n = (int)playlistCount;
  return ((i % n) + n) % n;
}

static GifSlot *findSlot(int index) {
  for (GifSlot &s : slots) {
    if (s.index == index) return &s;
  }
  return nullptr;
}

static bool slotReady(const GifSlot *s) {
  return s && s->data && s->loaded == s->len;
}

static void stopLoading() {
  if (!loadingSlot) return;
  loadingFile.close();
  loadingSlot = nullptr;
  busIdle();
}

static void releaseSlot(GifSlot *s) {
  if (s == loadingSlot) stopLoading();
  if (s->data) free(s->data);
  *s = GifSlot();
}

// Gives the RAM back but keeps the slot, so the entry is not retried every frame.
static void markSlotFailed(GifSlot *s) {
  if (s == loadingSlot) stopLoading();
  if (s->data) free(s->data);
  s->data = nullptr;
  s->loaded = 0;
  s->failed = true;
}

static bool inCacheWindow(int index) {
  const int cur = (int)playlistIndex;
  return index == cur || index == wrapIndex(cur - 1) || index == wrapIndex(cur + 1);
}

static void evictOutsideWindow() {
  for (GifSlot &s : slots) {
    if (s.index >= 0 && !inCacheWindow(s.index)) releaseSlot(&s);
  }
}

static GifSlot *claimSlot(int index) {
  GifSlot *s = findSlot(-1);
  if (s) s->index = index;
  return s;
}

// Opens the slot's file for chunked reads; the caller still has to supply data.
static bool openSlotFile(GifSlot *s) {
  busIdle();
  loadingFile = SD.open(playlist[s->index]);
  if (!loadingFile) {
    Serial.printf("SD.open failed: %s\n", playlist[s->index]);
    return false;
  }
  s->len = loadingFile.size();
  s->loaded = 0;
  if (s->len == 0 || s->len > MAX_GIF_BYTES) {
    Serial.printf("GIF size bad: %u (max %u)\n", (unsigned)s->len, (unsigned)MAX_GIF_BYTES);
    loadingFile.close();
    return false;
  }
  loadingSlot = s;
  return true;
}

// Reads the next chunk of the in-flight file. False means the load failed.
static bool loadChunk() {
  GifSlot *s = loadingSlot;
  size_t want = s->len - s->loaded;
  if (want > LOAD_CHUNK_BYTES) want = LOAD_CHUNK_BYTES;

  size_t got = loadingFile.read(s->data + s->loaded, want);
  busIdle();
  if (got != want) {
    Serial.printf("Short read on [%d] at %u / %u\n", s->index, (unsigned)(s->loaded + got),
                  (unsigned)s->len);
    markSlotFailed(s);
    return false;
  }

  s->loaded += got;
  if (s->loaded == s->len) {
    stopLoading();
    Serial.printf("In RAM: [%d] %s (%u KB)\n", s->index, playlist[s->index],
                  (unsigned)(s->len / 1024));
  }
  return true;
}

// One bounded piece of background caching. Returns true if it used the SD bus.
static bool preloadStep() {
  if (playlistCount < 2) return false;

  if (loadingSlot) {
    const unsigned long t0 = millis();
    loadChunk();
    lastChunkMs = millis() - t0;
    return true;
  }

  const int ahead = wrapIndex((int)playlistIndex + travelDir);
  const int behind = wrapIndex((int)playlistIndex - travelDir);
  const int order[2] = {ahead, behind};
  const int candidates = (ahead == behind) ? 1 : 2;

  for (int k = 0; k < candidates; k++) {
    if (findSlot(order[k])) continue;  // cached already, or known not to fit

    GifSlot *s = claimSlot(order[k]);
    if (!s) return false;
    if (!openSlotFile(s)) {
      markSlotFailed(s);
      return true;
    }

    // Preloads use PSRAM only, so caching can never starve the internal heap.
    s->data = allocPsram(s->len);
    if (!s->data && k == 0) {
      // Not enough room for both neighbours: the one ahead is the likelier next
      // press, so it takes the space of the one behind.
      GifSlot *other = findSlot(behind);
      if (other && other->data) {
        releaseSlot(other);
        s->data = allocPsram(s->len);
      }
    }
    if (!s->data) {
      Serial.printf("No room to cache [%d] (%u KB); it will load on demand\n", s->index,
                    (unsigned)(s->len / 1024));
      markSlotFailed(s);
    }
    return true;
  }
  return false;
}

// Blocks until playlist[index] is fully in RAM, reading in chunks so the buttons
// stay live. Returns LOAD_OK, LOAD_FAILED, or a button delta if the user moved on.
static int loadVisibleGif(int index) {
  GifSlot *s = findSlot(index);
  if (slotReady(s)) return LOAD_OK;

  // Only one read runs at a time: an unfinished preload of another GIF is dropped.
  if (loadingSlot && loadingSlot != s) releaseSlot(loadingSlot);
  // A slot that failed as a preload gets a fresh try, now that eviction is allowed.
  if (s && s != loadingSlot) {
    releaseSlot(s);
    s = nullptr;
  }

  if (!s) {
    s = claimSlot(index);
    if (!s) return LOAD_FAILED;
    if (!openSlotFile(s)) {
      markSlotFailed(s);
      return LOAD_FAILED;
    }
    // The GIF on screen outranks its neighbours: evict them until it fits, and
    // fall back to the internal heap as a last resort.
    s->data = allocPsram(s->len);
    for (GifSlot &other : slots) {
      if (s->data) break;
      if (&other == s || !other.data) continue;
      releaseSlot(&other);
      s->data = allocPsram(s->len);
    }
    if (!s->data) s->data = (uint8_t *)malloc(s->len);
    if (!s->data) {
      Serial.printf("No RAM for GIF (%u bytes) — need PSRAM?\n", (unsigned)s->len);
      markSlotFailed(s);
      return LOAD_FAILED;
    }
  }

  while (loadingSlot == s) {
    if (!loadChunk()) return LOAD_FAILED;
    if (loadingSlot != s) break;  // finished
    int delta = readButtonDelta();
    if (delta != 0) return delta;
  }
  return LOAD_OK;
}

// Plays playlist[playlistIndex], stepping on in `dir` past entries that will not
// load. A press during a slow SD load retargets right away instead of being lost.
static bool showCurrentEntry(int dir) {
  if (gifDecoderReady) {
    gif.close();
    gifDecoderReady = false;
  }
  gifData = nullptr;
  gifDataLen = 0;

  for (size_t attempt = 0; attempt < playlistCount;) {
    travelDir = dir;
    evictOutsideWindow();

    const int index = (int)playlistIndex;
    Serial.printf("Show [%d] %s (%s)\n", index, playlist[index],
                  slotReady(findSlot(index)) ? "cached" : "loading from SD");

    int rc = loadVisibleGif(index);
    if (rc == LOAD_OK) {
      GifSlot *s = findSlot(index);
      gifData = s->data;
      gifDataLen = s->len;
      if (openGifDecoder()) return true;
      gifData = nullptr;
      gifDataLen = 0;
      markSlotFailed(s);
      rc = LOAD_FAILED;
    }

    if (rc == LOAD_FAILED) {
      Serial.printf("Skip unloadable [%d]\n", index);
      attempt++;
    } else {
      dir = rc;  // button pressed mid-load: go where the user is heading
      attempt = 0;
    }
    playlistIndex = (size_t)wrapIndex(index + dir);
  }

  Serial.println("No playable GIF");
  return false;
}

// Spends the rest of a frame's display time watching the buttons and filling the
// cache. Returns a button delta, or 0 once the frame time is up.
static int waitOutFrame(unsigned long frameStart, int frameMs) {
  unsigned long preloadMs = 0;
  for (;;) {
    int delta = readButtonDelta();
    if (delta != 0) return delta;

    long remaining = (long)frameMs - (long)(millis() - frameStart);
    // Spare frame time always goes to the cache. Frames with none still give it
    // a small budget, so GIFs that never idle get their neighbours loaded too.
    if (preloadMs < PRELOAD_MS_PER_FRAME || remaining > (long)lastChunkMs) {
      const unsigned long t0 = millis();
      if (preloadStep()) {
        const unsigned long spent = millis() - t0;
        preloadMs += spent > 0 ? spent : 1;  // always advances, so the budget ends
        continue;
      }
    }
    if (remaining <= 0) return 0;
    delay(remaining > 10 ? 10 : remaining);
  }
}

// Returns frames played (>=0), or a negative button delta (-1 / -2 encoding):
//   play interrupted by prev => return -1
//   play interrupted by next => return -2
static int playOnePass() {
  fbClear(GC9A01A_BLACK);
  int frames = 0;
  int delayMs = 0;

  for (;;) {
    // 1 = frame decoded, more follow; 0 = that was the last one (still decoded
    // unless the file simply ended); negative = error.
    const int rc = gif.playFrame(false, &delayMs);
    if (rc < 0 || (rc == 0 && gif.getLastError() != GIF_SUCCESS)) break;

    // A press seen while this frame was decoding: switch now rather than spend
    // time drawing a frame that is about to be replaced.
    int delta = readButtonDelta();
    if (delta == 0) {
      const unsigned long frameStart = millis();
      flushFramebuffer();
      frames++;
      delta = waitOutFrame(frameStart, delayMs);
    }
    if (delta != 0) {
      return (delta > 0) ? -2 : -1;
    }
    if (rc == 0) break;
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
  initButtons();

#if defined(ARDUINO_ADAFRUIT_QTPY_ESP32S3) || defined(ARDUINO_ADAFRUIT_QTPY_ESP32S3_NOPSRAM)
  SPI.begin(SCK, MISO, MOSI);
#else
  SPI.begin();
#endif

  delay(150);

  tft.begin(TFT_SPI_HZ);
  tft.setRotation(0);

#if BOOT_COLOR_TEST
  displaySelfTest();
#endif

  if (!initFramebuffer()) {
    splash("No RAM", GC9A01A_MAGENTA);
    return;
  }

  gif.begin(LITTLE_ENDIAN_PIXELS);

#if GIF_SOURCE == GIF_SOURCE_FLASH
  gifData = (uint8_t *)sample_gif;
  gifDataLen = sample_gif_len;
  Serial.printf("Using embedded GIF (%u bytes, ~5 frames in bundled sample)\n",
                (unsigned)gifDataLen);
  if (!openGifDecoder()) {
    splash("Bad GIF", GC9A01A_MAGENTA);
    return;
  }
#else
  if (!mountSD()) {
    splash("SD?", GC9A01A_RED);
    while (!mountSD()) delay(1500);
  }
  if (!buildPlaylist()) {
    splash("No GIF", GC9A01A_YELLOW);
    Serial.println("Put real .gif files (GIF87a/GIF89a) in /gifs/ — not WebP/PNG renamed");
    return;
  }
  if (!showCurrentEntry(1)) {
    splash("Bad GIF", GC9A01A_MAGENTA);
    return;
  }
  Serial.printf("Using SD: %s (%u of %u)\n", playlist[playlistIndex],
                (unsigned)(playlistIndex + 1), (unsigned)playlistCount);
#endif

  Serial.printf("Canvas %dx%d, loop meta=%d\n", gif.getCanvasWidth(),
                gif.getCanvasHeight(), gif.getLoopCount());
}

void loop() {
  if (!gifDecoderReady) {
    splash("No GIF", GC9A01A_YELLOW);
    delay(2000);
    return;
  }

  int result = playOnePass();

#if GIF_SOURCE == GIF_SOURCE_SD
  if (result < 0) {
    int delta = (result == -2) ? 1 : -1;
    playlistIndex = (size_t)wrapIndex((int)playlistIndex + delta);
    if (!showCurrentEntry(delta)) {
      splash("Bad GIF", GC9A01A_MAGENTA);
      delay(1000);
    }
    return;
  }
#endif

  Serial.printf("Played %d frames\n", result);

  // reset() can leave disposal state dirty; clean reopen avoids the black crawl.
  gif.close();
  gifDecoderReady = false;
  openGifDecoder();
}
