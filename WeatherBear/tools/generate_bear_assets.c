#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
  ASSET_WIDTH = 90,
  ASSET_HEIGHT = 110,
};

typedef struct {
  const char *source_name;
  const char *symbol_name;
} AssetDefinition;

static const AssetDefinition kAssets[] = {
    {"bear_body.png", "BearBody"},
    {"cold_outfit.png", "ColdOutfit"},
    {"eyes_open.png", "EyesOpen"},
    {"eyes_closed.png", "EyesClosed"},
    {"hot_outfit.png", "HotOutfit"},
    {"rain_outfit.png", "RainOutfit"},
};

static uint16_t rgb565(uint8_t red, uint8_t green, uint8_t blue) {
  return (uint16_t)(((red & 0xF8) << 8) | ((green & 0xFC) << 3) |
                    (blue >> 3));
}

static uint8_t unpremultiply(uint8_t component, uint8_t alpha) {
  int value = ((int)component * 255 + (int)alpha / 2) / (int)alpha;
  return (uint8_t)(value > 255 ? 255 : value);
}

static uint16_t pixel_color(const uint8_t *pixel) {
  return rgb565(unpremultiply(pixel[0], pixel[3]),
                unpremultiply(pixel[1], pixel[3]),
                unpremultiply(pixel[2], pixel[3]));
}

static uint8_t *load_rgba(const char *path) {
  CFURLRef url = CFURLCreateFromFileSystemRepresentation(
      NULL, (const UInt8 *)path, (CFIndex)strlen(path), false);
  if (url == NULL) {
    fprintf(stderr, "Could not create a URL for %s\n", path);
    return NULL;
  }

  CGImageSourceRef source = CGImageSourceCreateWithURL(url, NULL);
  CFRelease(url);
  if (source == NULL) {
    fprintf(stderr, "Could not read %s\n", path);
    return NULL;
  }

  CGImageRef image = CGImageSourceCreateImageAtIndex(source, 0, NULL);
  CFRelease(source);
  if (image == NULL) {
    fprintf(stderr, "Could not decode %s\n", path);
    return NULL;
  }

  if (CGImageGetWidth(image) != ASSET_WIDTH ||
      CGImageGetHeight(image) != ASSET_HEIGHT) {
    fprintf(stderr, "%s must be %dx%d, got %zux%zu\n", path, ASSET_WIDTH,
            ASSET_HEIGHT, CGImageGetWidth(image), CGImageGetHeight(image));
    CGImageRelease(image);
    return NULL;
  }

  const size_t bytes_per_row = ASSET_WIDTH * 4;
  uint8_t *rgba = calloc(ASSET_HEIGHT, bytes_per_row);
  CGColorSpaceRef color_space = CGColorSpaceCreateDeviceRGB();
  CGContextRef context = CGBitmapContextCreate(
      rgba, ASSET_WIDTH, ASSET_HEIGHT, 8, bytes_per_row, color_space,
      kCGImageAlphaPremultipliedLast | kCGBitmapByteOrder32Big);
  CGColorSpaceRelease(color_space);

  if (rgba == NULL || context == NULL) {
    fprintf(stderr, "Could not create an RGBA bitmap for %s\n", path);
    free(rgba);
    CGImageRelease(image);
    if (context != NULL) {
      CGContextRelease(context);
    }
    return NULL;
  }

  // Drawing directly into this bitmap stores row zero at the top, matching
  // the TFT's coordinate system.
  CGContextSetInterpolationQuality(context, kCGInterpolationNone);
  CGContextDrawImage(context, CGRectMake(0, 0, ASSET_WIDTH, ASSET_HEIGHT),
                     image);

  CGContextRelease(context);
  CGImageRelease(image);
  return rgba;
}

static int write_asset(FILE *output, const char *source_directory,
                       const AssetDefinition *asset) {
  char input_path[4096];
  int path_length = snprintf(input_path, sizeof(input_path), "%s/%s",
                             source_directory, asset->source_name);
  if (path_length < 0 || (size_t)path_length >= sizeof(input_path)) {
    fprintf(stderr, "Asset path is too long: %s\n", asset->source_name);
    return -1;
  }

  uint8_t *rgba = load_rgba(input_path);
  if (rgba == NULL) {
    return -1;
  }

  fprintf(output, "static const BearAssetRun k%sRuns[] = {\n",
          asset->symbol_name);
  unsigned int run_count = 0;

  for (int y = 0; y < ASSET_HEIGHT; ++y) {
    int x = 0;
    while (x < ASSET_WIDTH) {
      const uint8_t *pixel = rgba + (y * ASSET_WIDTH + x) * 4;
      if (pixel[3] < 128) {
        ++x;
        continue;
      }

      const uint16_t color = pixel_color(pixel);
      int length = 1;
      while (x + length < ASSET_WIDTH) {
        const uint8_t *next = rgba + (y * ASSET_WIDTH + x + length) * 4;
        if (next[3] < 128 || pixel_color(next) != color) {
          break;
        }
        ++length;
      }

      fprintf(output, "  {%d, %d, %d, 0x%04X},\n", x, y, length, color);
      ++run_count;
      x += length;
    }
  }

  fprintf(output, "};\n");
  fprintf(output,
          "static const BearAsset %s = {k%sRuns, "
          "static_cast<uint16_t>(sizeof(k%sRuns) / sizeof(k%sRuns[0]))};\n\n",
          asset->symbol_name, asset->symbol_name, asset->symbol_name,
          asset->symbol_name);
  fprintf(stdout, "%s: %u color runs\n", asset->source_name, run_count);
  free(rgba);
  return 0;
}

int main(int argc, char **argv) {
  if (argc != 3) {
    fprintf(stderr, "Usage: %s SOURCE_DIRECTORY OUTPUT_HEADER\n", argv[0]);
    return 2;
  }

  FILE *output = fopen(argv[2], "w");
  if (output == NULL) {
    perror(argv[2]);
    return 1;
  }

  fputs("// Generated from ../Images/*.png by tools/generate_bear_assets.c.\n"
        "// Do not edit this file by hand; edit the root Images folder and regenerate it.\n"
        "#pragma once\n\n"
        "#include <Arduino.h>\n\n"
        "struct BearAssetRun {\n"
        "  uint8_t x;\n"
        "  uint8_t y;\n"
        "  uint8_t length;\n"
        "  uint16_t color;\n"
        "};\n\n"
        "struct BearAsset {\n"
        "  const BearAssetRun *runs;\n"
        "  uint16_t runCount;\n"
        "};\n\n"
        "namespace BearAssets {\n"
        "constexpr uint8_t WIDTH = 90;\n"
        "constexpr uint8_t HEIGHT = 110;\n\n",
        output);

  const size_t asset_count = sizeof(kAssets) / sizeof(kAssets[0]);
  for (size_t index = 0; index < asset_count; ++index) {
    if (write_asset(output, argv[1], &kAssets[index]) != 0) {
      fclose(output);
      return 1;
    }
  }

  fputs("}  // namespace BearAssets\n", output);
  if (fclose(output) != 0) {
    perror(argv[2]);
    return 1;
  }
  return 0;
}
