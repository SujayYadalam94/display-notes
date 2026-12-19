// love_notes.ino
//
// Firmware for the Seeed XIAO 7.5" ePaper Panel (800x480, black/white, ESP32-C3).
//
// What it does, every CHECK_INTERVAL_MIN minutes:
//   1. Wakes up and joins Wi-Fi.
//   2. Downloads the tiny file display/meta.json from GitHub and reads its "id".
//   3. If the id is the same as last time: goes straight back to sleep.
//      The screen is not touched, which saves battery and avoids flicker.
//   4. If the id is new: downloads display/message.bin (48,000 bytes) straight
//      into the display's frame buffer, checks it, and redraws the screen.
//   5. Sleeps again. ePaper keeps showing its picture with the power off.
//
// Pressing the Reset button behind the stand makes it check immediately.
//
// Files next to this one:
//   driver.h          tells the Seeed_GFX library which screen this is
//   image_format.h    the exact layout of message.bin (shared with the web page)
//   secrets.h         YOUR Wi-Fi and GitHub details (copy secrets.example.h)
//
// Arduino IDE settings (Tools menu):
//   Board:            XIAO_ESP32C3 (esp32 core by Espressif)
//   Partition Scheme: No OTA (2MB APP/2MB SPIFFS)   <- needed, or "Sketch too big"
// Library: Seeed_GFX (and TFT_eSPI must NOT be installed).

#include <WiFi.h>
#include <NetworkClientSecure.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <LittleFS.h>
#include <esp_sleep.h>
#include <esp_timer.h>
#include <driver/usb_serial_jtag.h>

#include "TFT_eSPI.h"  // this is Seeed_GFX; it reads driver.h
#include "image_format.h"
#include "secrets.h"

// ============================================================================
// Settings you may want to change
// ============================================================================

// How often the panel wakes up to look for a new note. Shorter = notes arrive
// sooner but the battery drains faster.
#define CHECK_INTERVAL_MIN 20

// 1 = the notes live in a PRIVATE GitHub repo (needs GITHUB_TOKEN in secrets.h).
// 0 = the notes live in a PUBLIC repo (no token needed; GitHub may serve a copy
//     that is up to about 5 minutes old, which is fine).
#define REPO_IS_PRIVATE 1

// Set to 1 only if black and white come out swapped on the panel.
#define INVERT_IMAGE 0

// After this many failed checks in a row (12 x 20 min = 4 hours), a small
// "offline" label is added in the bottom-right corner. The note stays visible.
#define MAX_FAILURES_BEFORE_NOTE 12

// Set to 1 to draw a test picture instead of running normally. Use it to check
// the screen and the image format. See README, "Troubleshooting".
#define SHOW_TEST_PATTERN 0

// HTTPS security. With 0 (recommended) the panel checks that it is really
// talking to GitHub, using the list of trusted certificate authorities built
// into the ESP32 software. With 1 it accepts any server: the connection is
// still encrypted, but someone on the same Wi-Fi could pretend to be GitHub,
// show a fake picture, and read the GitHub token. Only use 1 for debugging.
#define ALLOW_INSECURE_TLS 0

#define WIFI_TIMEOUT_SEC 15   // give up joining Wi-Fi after this long
#define HTTP_TIMEOUT_MS 10000 // give up on a stalled download after this long
#define AWAKE_LIMIT_SEC 120   // safety net: never stay awake longer than this

// Uploading a new program only works while the panel is awake. So when Reset
// is pressed AND the panel is plugged into a computer, it stays awake this many
// extra seconds before sleeping. (On battery or a plain charger it does not.)
#define UPLOAD_WINDOW_SEC 45

// The welcome screen shown the very first time the panel is switched on.
// Change the words here; change the drawing in drawWelcomeScreen() below.
static const char *WELCOME_LINE_1 = "Hello, my love";
static const char *WELCOME_LINE_2 = "A note is on its way to you...";

// ============================================================================
// State
// ============================================================================

#ifndef EPAPER_ENABLE
#error "Seeed_GFX did not pick up driver.h. Is driver.h next to this sketch, and is TFT_eSPI uninstalled?"
#endif

EPaper epaper;               // the screen, with its 48,000-byte frame buffer
Preferences prefs;           // small settings that survive power loss
NetworkClientSecure tls;     // the encrypted connection to GitHub
HTTPClient http;

bool displayStarted = false; // true once epaper.begin() has run this wake

// Why the last check failed. Shown in the "offline" label so she can read it
// out to you over the phone.
enum Problem : uint8_t { PROBLEM_NONE, PROBLEM_WIFI, PROBLEM_SERVER, PROBLEM_IMAGE };

// RTC_DATA_ATTR variables keep their value during deep sleep (but not when the
// panel is switched off or reset).
RTC_DATA_ATTR uint16_t failuresInARow = 0;
RTC_DATA_ATTR uint8_t lastProblem = PROBLEM_NONE;
RTC_DATA_ATTR int16_t lastHttpCode = 0;

enum CheckResult { CHECK_UNCHANGED, CHECK_NEW_IMAGE, CHECK_FAILED };

// ============================================================================
// Sleeping
// ============================================================================

static uint64_t sleepMicroseconds() {
  return (uint64_t)CHECK_INTERVAL_MIN * 60ULL * 1000000ULL;
}

void goToSleep(bool startedByHand) {
  http.end();
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
  if (displayStarted) epaper.sleep();  // puts the screen's own chip to sleep too
  prefs.end();
  Serial.printf("Finished after %lu ms.\n", (unsigned long)millis());

  if (startedByHand && usb_serial_jtag_is_connected()) {
    Serial.printf("Plugged into a computer: staying awake %d s so you can upload. Press Upload now.\n", UPLOAD_WINDOW_SEC);
    Serial.flush();
    delay(UPLOAD_WINDOW_SEC * 1000UL);
  }
  Serial.printf("Sleeping %d minutes.\n", CHECK_INTERVAL_MIN);
  Serial.flush();
  esp_sleep_enable_timer_wakeup(sleepMicroseconds());
  esp_deep_sleep_start();  // never returns; the next wake starts at setup()
}

// Safety net. If anything hangs (a stuck download, a screen that never reports
// "done"), this fires and forces sleep so the battery is not drained.
static void awakeLimitReached(void *) {
  if (failuresInARow < 60000) failuresInARow++;
  esp_sleep_enable_timer_wakeup(sleepMicroseconds());
  esp_deep_sleep_start();
}

void startAwakeLimit() {
  esp_timer_create_args_t args = {};
  args.callback = awakeLimitReached;
  args.name = "awake_limit";
  esp_timer_handle_t timer;
  if (esp_timer_create(&args, &timer) == ESP_OK) {
    esp_timer_start_once(timer, (uint64_t)AWAKE_LIMIT_SEC * 1000000ULL);
  }
}

// ============================================================================
// Screen helpers
// ============================================================================

// Switches the screen's chip on. Only call this when a redraw is certain to
// follow: epaper.update() is what switches the chip off again afterwards.
// (The frame buffer exists from the start and can be filled before this.)
void startDisplay() {
  if (displayStarted) return;
  epaper.begin();
  displayStarted = true;
}

// The display's frame buffer: IMAGE_BYTES bytes in the format of image_format.h.
uint8_t *frameBuffer() {
  return (uint8_t *)epaper.getPointer();
}

// *** Customise the welcome screen here. ***
// The screen is 800 wide and 480 tall; (0, 0) is the top-left corner.
void drawWelcomeScreen() {
  epaper.fillScreen(TFT_WHITE);

  // A heart: two circles and a triangle.
  const int cx = 400, cy = 130;
  epaper.fillCircle(cx - 34, cy, 36, TFT_BLACK);
  epaper.fillCircle(cx + 34, cy, 36, TFT_BLACK);
  epaper.fillTriangle(cx - 66, cy + 16, cx + 66, cy + 16, cx, cy + 92, TFT_BLACK);

  epaper.setTextColor(TFT_BLACK);
  epaper.setTextDatum(MC_DATUM);  // x, y below are the middle of the text
  epaper.setFreeFont(&FreeSerifBoldItalic24pt7b);
  epaper.drawString(WELCOME_LINE_1, 400, 300);
  epaper.setFreeFont(&FreeSerifItalic18pt7b);
  epaper.drawString(WELCOME_LINE_2, 400, 370);
}

// A small boxed label in the bottom-right corner, drawn over the current picture.
void drawOfflineLabel() {
  String text = "offline";
  if (lastProblem == PROBLEM_WIFI) text = "offline: no Wi-Fi";
  if (lastProblem == PROBLEM_SERVER) text = "offline: GitHub error " + String(lastHttpCode);
  if (lastProblem == PROBLEM_IMAGE) text = "offline: bad image";

  epaper.setTextFont(2);  // small built-in font
  epaper.setTextDatum(TL_DATUM);
  int w = epaper.textWidth(text, 2) + 12;
  int h = 22;
  int x = IMAGE_WIDTH - w - 6;
  int y = IMAGE_HEIGHT - h - 6;
  epaper.fillRect(x, y, w, h, TFT_WHITE);
  epaper.drawRect(x, y, w, h, TFT_BLACK);
  epaper.setTextColor(TFT_BLACK);
  epaper.drawString(text, x + 6, y + 3, 2);
}

// A copy of the picture on screen is kept in the panel's flash storage. The
// frame buffer is lost during sleep, so this copy is what lets the panel add
// or remove the "offline" label without erasing the note.
static const char *IMAGE_COPY_PATH = "/last.bin";

bool saveImageCopy() {
  if (!LittleFS.begin(true)) return false;  // true = format the storage on first use
  File file = LittleFS.open(IMAGE_COPY_PATH, "w");
  if (!file) return false;
  size_t written = file.write(frameBuffer(), IMAGE_BYTES);
  file.close();
  return written == IMAGE_BYTES;
}

bool loadImageCopy() {
  if (!LittleFS.begin(true)) return false;
  File file = LittleFS.open(IMAGE_COPY_PATH, "r");
  if (!file) return false;
  bool ok = file.size() == IMAGE_BYTES && file.read(frameBuffer(), IMAGE_BYTES) == IMAGE_BYTES;
  file.close();
  return ok;
}

// Puts the last note (or the welcome screen, if there has never been a note)
// back into the frame buffer.
void restoreLastPicture() {
  startDisplay();
  if (!loadImageCopy()) drawWelcomeScreen();
}

#if SHOW_TEST_PATTERN
void showTestPattern() {
  Serial.println("SHOW_TEST_PATTERN is on: drawing the test picture.");
  startDisplay();
  uint8_t *frame = frameBuffer();
  // Written bit by bit with the rules from image_format.h, exactly as a
  // downloaded message.bin would arrive.
  for (int y = 0; y < IMAGE_HEIGHT; y++) {
    for (int x = 0; x < IMAGE_WIDTH; x++) {
      imageSetPixel(frame, x, y, testPatternIsBlack(x, y));
    }
  }
  // These words are drawn by the library itself, for comparison.
  epaper.setTextColor(TFT_BLACK);
  epaper.setTextDatum(TL_DATUM);
  epaper.drawString("<- black block = TOP-LEFT corner", 96, 10, 4);
  epaper.drawString("White background, black frame, stripes above, fine lines below.", 100, 240, 2);
  epaper.drawString("If black and white are swapped, set INVERT_IMAGE to 1.", 100, 400, 2);
  epaper.update();
  epaper.sleep();
  Serial.println("Done. Sleeping until Reset is pressed.");
  Serial.flush();
  esp_deep_sleep_start();  // no timer set: sleeps until Reset
}
#endif

// ============================================================================
// Network helpers
// ============================================================================

bool connectWifi() {
  Serial.printf("Joining Wi-Fi \"%s\"...\n", WIFI_SSID);
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  uint32_t start = millis();
  while (WiFi.status() != WL_CONNECTED) {
    if (millis() - start > WIFI_TIMEOUT_SEC * 1000UL) {
      Serial.println("Wi-Fi: timed out.");
      return false;
    }
    delay(100);
  }
  Serial.printf("Wi-Fi: connected in %lu ms, signal %d dBm.\n", (unsigned long)(millis() - start), WiFi.RSSI());
  return true;
}

// Where a file in the repo's display/ folder is downloaded from.
String fileUrl(const char *name) {
#if REPO_IS_PRIVATE
  // GitHub API. Works for private repos (with a token) and is never cached.
  return String("https://api.github.com/repos/") + GITHUB_OWNER + "/" + GITHUB_REPO +
         "/contents/display/" + name + "?ref=" + GITHUB_BRANCH;
#else
  // Plain "raw" download. No token needed, but only works for public repos.
  return String("https://raw.githubusercontent.com/") + GITHUB_OWNER + "/" + GITHUB_REPO + "/" +
         GITHUB_BRANCH + "/display/" + name;
#endif
}

// Starts downloading a file. Returns the HTTP status code (200 = OK), or a
// negative number if the connection itself failed.
int startDownload(const char *name) {
  if (!http.begin(tls, fileUrl(name))) return -1;
  http.setConnectTimeout(HTTP_TIMEOUT_MS);
  http.setTimeout(HTTP_TIMEOUT_MS);
  http.setUserAgent("love-notes-panel");
#if REPO_IS_PRIVATE
  http.addHeader("Authorization", String("Bearer ") + GITHUB_TOKEN);
  http.addHeader("Accept", "application/vnd.github.raw+json");  // "send the file itself"
  http.addHeader("X-GitHub-Api-Version", "2022-11-28");
#endif
  int code = http.GET();
  lastHttpCode = (int16_t)code;
  return code;
}

// Explains a failed download in the Serial Monitor.
void logDownloadFailure(const char *name, int code) {
  if (code < 0) {
    Serial.printf("%s: could not connect to GitHub (%s).\n", name, HTTPClient::errorToString(code).c_str());
  } else if (code == 401) {
    Serial.printf("%s: GitHub answered 401: the token in secrets.h is wrong or expired.\n", name);
  } else if (code == 404) {
    Serial.printf("%s: GitHub answered 404: no note has been sent yet, or the repo name, branch or token is wrong.\n", name);
  } else {
    Serial.printf("%s: GitHub answered %d.\n", name, code);
  }
}

// Pulls one text value out of a small JSON document, e.g. the id from
// {"id": "20260101T120000Z-ab12", ...}. Enough for meta.json; not a full parser.
String jsonText(const String &json, const char *key) {
  String quotedKey = String("\"") + key + "\"";
  int keyAt = json.indexOf(quotedKey);
  if (keyAt < 0) return "";
  int colon = json.indexOf(':', keyAt + quotedKey.length());
  if (colon < 0) return "";
  int open = json.indexOf('"', colon + 1);
  if (open < 0) return "";
  int close = json.indexOf('"', open + 1);
  if (close < 0) return "";
  return json.substring(open + 1, close);
}

// Receives the bytes of message.bin as they arrive and puts them directly into
// the display's frame buffer, so the image is never held in memory twice.
class FrameSink : public Stream {
public:
  FrameSink(uint8_t *buffer, size_t capacity) : _buffer(buffer), _capacity(capacity) {}

  size_t write(uint8_t value) override { return write(&value, 1); }

  size_t write(const uint8_t *data, size_t length) override {
    for (size_t i = 0; i < length; i++) {
      if (_received + i < _capacity) _buffer[_received + i] = data[i];  // extra bytes are dropped
    }
    _received += length;
    return length;
  }

  size_t received() const { return _received; }  // total bytes the server sent

  // A Stream must also be readable; this one has nothing to read.
  int available() override { return 0; }
  int read() override { return -1; }
  int peek() override { return -1; }

private:
  uint8_t *_buffer;
  size_t _capacity;
  size_t _received = 0;
};

// Downloads message.bin into the frame buffer and checks it.
bool downloadImage(const String &expectedCrc) {
  int code = startDownload("message.bin");
  if (code != HTTP_CODE_OK) {
    logDownloadFailure("message.bin", code);
    http.end();
    lastProblem = PROBLEM_SERVER;
    return false;
  }

  uint8_t *frame = frameBuffer();
  if (frame == nullptr) {  // would mean the panel ran out of memory at start-up
    http.end();
    lastProblem = PROBLEM_IMAGE;
    return false;
  }
  FrameSink sink(frame, IMAGE_BYTES);
  int result = http.writeToStream(&sink);
  http.end();

  if (result < 0 || sink.received() != IMAGE_BYTES) {
    Serial.printf("message.bin: got %u bytes, expected %u.\n", (unsigned)sink.received(), (unsigned)IMAGE_BYTES);
    lastProblem = PROBLEM_IMAGE;
    return false;
  }

  char crcHex[9];
  snprintf(crcHex, sizeof(crcHex), "%08lx", (unsigned long)crc32Update(0, frame, IMAGE_BYTES));
  if (expectedCrc.length() > 0 && !expectedCrc.equalsIgnoreCase(crcHex)) {
    // meta.json and message.bin do not belong together, e.g. the panel woke
    // up in the middle of a send. Try again next time.
    Serial.printf("message.bin: checksum %s does not match meta.json (%s).\n", crcHex, expectedCrc.c_str());
    lastProblem = PROBLEM_IMAGE;
    return false;
  }

#if INVERT_IMAGE
  for (size_t i = 0; i < IMAGE_BYTES; i++) frame[i] = ~frame[i];
#endif
  return true;
}

// The whole "is there a new note?" step. On CHECK_NEW_IMAGE the new picture is
// in the frame buffer, ready to be shown, and newId holds its id.
CheckResult checkForNewNote(const String &lastId, String &newId) {
  if (!connectWifi()) {
    lastProblem = PROBLEM_WIFI;
    return CHECK_FAILED;
  }

#if ALLOW_INSECURE_TLS
  tls.setInsecure();
#else
  tls.useBuiltinCACertBundle();
#endif

  int code = startDownload("meta.json");
  if (code != HTTP_CODE_OK) {
    logDownloadFailure("meta.json", code);
    http.end();
    lastProblem = PROBLEM_SERVER;
    return CHECK_FAILED;
  }
  String meta = http.getString();
  http.end();

  newId = jsonText(meta, "id");
  String crc = jsonText(meta, "crc32");
  if (newId.length() == 0 || newId.length() > 64) {
    Serial.println("meta.json: no usable \"id\" in it.");
    lastProblem = PROBLEM_IMAGE;
    return CHECK_FAILED;
  }
  Serial.printf("meta.json: id %s (shown now: %s).\n", newId.c_str(), lastId.length() ? lastId.c_str() : "none");

  if (newId == lastId) return CHECK_UNCHANGED;

  // The screen itself is not switched on yet: if the download fails, it must
  // stay exactly as it is.
  if (!downloadImage(crc)) return CHECK_FAILED;
  return CHECK_NEW_IMAGE;
}

// ============================================================================
// Main program: runs once per wake, then sleeps
// ============================================================================

void setup() {
  startAwakeLimit();
  Serial.begin(115200);

  bool wokeByTimer = esp_reset_reason() == ESP_RST_DEEPSLEEP;  // false after power-on or Reset
  if (!wokeByTimer) delay(1500);  // switched on or Reset pressed: give the Serial Monitor time to attach
  Serial.printf("\nLove Notes panel: %s.\n", wokeByTimer ? "timed wake-up" : "switched on / reset (checking now)");

#if SHOW_TEST_PATTERN
  showTestPattern();
#endif

  prefs.begin("lovenotes", false);
  String lastId = prefs.getString("lastId", "");
  bool labelShown = prefs.getBool("labelShown", false);

  // Very first boot: greet her before doing anything else.
  if (!prefs.getBool("welcomed", false)) {
    Serial.println("First boot: showing the welcome screen.");
    startDisplay();
    drawWelcomeScreen();
    epaper.update();  // full refresh; takes a few seconds
    prefs.putBool("welcomed", true);
  }

  String newId;
  CheckResult result = checkForNewNote(lastId, newId);

  if (result == CHECK_NEW_IMAGE) {
    Serial.println("New note: refreshing the screen.");
    startDisplay();
    epaper.update();  // full refresh, then the screen's chip goes back to sleep
    if (!saveImageCopy()) Serial.println("Warning: could not save a copy of the note.");
    prefs.putString("lastId", newId);
    if (labelShown) prefs.putBool("labelShown", false);
    failuresInARow = 0;
    lastProblem = PROBLEM_NONE;

  } else if (result == CHECK_UNCHANGED) {
    Serial.println(labelShown ? "No new note." : "No new note. Screen left alone.");
    failuresInARow = 0;
    lastProblem = PROBLEM_NONE;
    if (labelShown) {
      // Back online: redraw the note without the "offline" label.
      Serial.println("Back online: removing the offline label.");
      restoreLastPicture();
      epaper.update();
      prefs.putBool("labelShown", false);
    }

  } else {
    if (failuresInARow < 60000) failuresInARow++;
    Serial.printf("Check failed (%u in a row).\n", (unsigned)failuresInARow);
    if (failuresInARow < MAX_FAILURES_BEFORE_NOTE || labelShown) {
      Serial.println("Screen left alone.");
    } else {
      Serial.println("Offline for a long time: adding the offline label.");
      restoreLastPicture();
      drawOfflineLabel();
      epaper.update();
      prefs.putBool("labelShown", true);
    }
  }

  goToSleep(!wokeByTimer);
}

void loop() {
  // Never reached: setup() always ends in deep sleep.
}
