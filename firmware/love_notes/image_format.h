// image_format.h
//
// THE ONE PLACE that defines what message.bin looks like.
// The drawing page (web/index.html) and the panel firmware must both follow it.
// tools/test_format.sh checks that they do.
//
//   Size        800 x 480 pixels, black and white only
//   File size   exactly 48,000 bytes, no header
//   Layout      row by row from the top; 100 bytes per row
//   Bit order   the leftmost pixel of each byte is the highest bit (0x80)
//   Bit value   1 = WHITE, 0 = BLACK
//
// So pixel (x, y) lives in byte  y * 100 + x / 8,  bit mask  0x80 >> (x % 8).
//
// Why 1 = white: this is exactly how the Seeed_GFX library stores its own
// 1-bit frame buffer (Extensions/Sprite.cpp: any non-zero colour sets the bit,
// and fillScreen(TFT_WHITE) fills the buffer with 0xFF). Matching it means the
// firmware can copy the downloaded bytes straight into the display buffer.
//
// This file is plain C++ with no Arduino dependencies, so the same code is
// compiled on a laptop by the test.

#pragma once

#include <stddef.h>
#include <stdint.h>

static const int IMAGE_WIDTH = 800;
static const int IMAGE_HEIGHT = 480;
static const int IMAGE_BYTES_PER_ROW = IMAGE_WIDTH / 8;                    // 100
static const size_t IMAGE_BYTES = (size_t)IMAGE_BYTES_PER_ROW * IMAGE_HEIGHT;  // 48,000

// True if pixel (x, y) of an image in the format above is black.
static inline bool imagePixelIsBlack(const uint8_t *image, int x, int y) {
  uint8_t byte = image[y * IMAGE_BYTES_PER_ROW + (x >> 3)];
  uint8_t mask = 0x80 >> (x & 7);
  return (byte & mask) == 0;
}

// Sets pixel (x, y) to black or white.
static inline void imageSetPixel(uint8_t *image, int x, int y, bool black) {
  uint8_t *byte = &image[y * IMAGE_BYTES_PER_ROW + (x >> 3)];
  uint8_t mask = 0x80 >> (x & 7);
  if (black) {
    *byte &= ~mask;
  } else {
    *byte |= mask;
  }
}

// CRC-32 checksum (the common zlib/PNG variant). meta.json carries the CRC of
// message.bin so the panel can tell a complete, matching image from a partial
// or stale one. Call with crc = 0 to start; pass the result back in to continue.
static inline uint32_t crc32Update(uint32_t crc, const uint8_t *data, size_t length) {
  crc = ~crc;
  for (size_t i = 0; i < length; i++) {
    crc ^= data[i];
    for (int bit = 0; bit < 8; bit++) {
      crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
  }
  return ~crc;
}

// A fixed test picture, used by the round-trip test and by the firmware's
// SHOW_TEST_PATTERN mode. The drawing page has the same function in JavaScript.
// On the panel it should look like this:
//   - a thin black frame around the whole screen
//   - a solid black block in the TOP-LEFT corner only
//   - a band of vertical stripes across the middle
//   - a band of very fine lines lower down
static inline bool testPatternIsBlack(int x, int y) {
  if (x == 0 || y == 0 || x == IMAGE_WIDTH - 1 || y == IMAGE_HEIGHT - 1) return true;  // frame
  if (x < 80 && y < 40) return true;                                                   // corner block
  if (x == 9 && y == 50) return true;                                                  // one lone pixel
  if (y >= 100 && y < 200 && x >= 100 && x < 700) return ((x >> 3) & 1) != 0;          // 8-pixel stripes
  if (y >= 300 && y < 320 && x >= 100 && x < 700) return (x % 3) == 0;                 // fine lines
  return false;
}
