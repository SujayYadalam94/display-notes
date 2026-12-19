// decode_check.cpp
//
// Laptop-side half of the format test. It includes the firmware's real
// image_format.h, reads a message.bin produced by the web page's encoder, and
// checks that the firmware would see exactly the test picture.
//
// Run through tools/test_format.sh, not by hand.

#include <cstdio>
#include <cstring>
#include <vector>

#include "../firmware/love_notes/image_format.h"

int main(int argc, char **argv) {
  if (argc != 2) {
    fprintf(stderr, "usage: decode_check <message.bin>\n");
    return 2;
  }
  FILE *file = fopen(argv[1], "rb");
  if (!file) {
    fprintf(stderr, "cannot open %s\n", argv[1]);
    return 2;
  }
  std::vector<uint8_t> image(IMAGE_BYTES + 16);
  size_t length = fread(image.data(), 1, image.size(), file);
  fclose(file);

  if (length != IMAGE_BYTES) {
    printf("FAIL size is %zu bytes, firmware expects %zu\n", length, IMAGE_BYTES);
    return 1;
  }

  // 1. Read every pixel the way the firmware does and compare with the
  //    firmware's own definition of the test picture.
  long wrong = 0;
  for (int y = 0; y < IMAGE_HEIGHT; y++) {
    for (int x = 0; x < IMAGE_WIDTH; x++) {
      if (imagePixelIsBlack(image.data(), x, y) != testPatternIsBlack(x, y)) {
        if (wrong < 5) printf("FAIL pixel (%d, %d) is %s, expected %s\n", x, y,
                              imagePixelIsBlack(image.data(), x, y) ? "black" : "white",
                              testPatternIsBlack(x, y) ? "black" : "white");
        wrong++;
      }
    }
  }
  if (wrong) {
    printf("FAIL %ld pixels differ\n", wrong);
    return 1;
  }

  // 2. Build the same picture with the firmware's pixel writer and require the
  //    bytes to be identical (this is what SHOW_TEST_PATTERN draws).
  std::vector<uint8_t> built(IMAGE_BYTES, 0);
  for (int y = 0; y < IMAGE_HEIGHT; y++) {
    for (int x = 0; x < IMAGE_WIDTH; x++) {
      imageSetPixel(built.data(), x, y, testPatternIsBlack(x, y));
    }
  }
  if (memcmp(built.data(), image.data(), IMAGE_BYTES) != 0) {
    printf("FAIL bytes written by the firmware differ from the web page's\n");
    return 1;
  }

  printf("CRC %08lx\n", (unsigned long)crc32Update(0, image.data(), IMAGE_BYTES));
  return 0;
}
