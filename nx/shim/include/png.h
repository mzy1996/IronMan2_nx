// Simplified libpng API stub.  iOS bundles store textures as CgBI PNGs (decoded by cgbi.c without
// libpng); plain PNGs are reported as unreadable until a decoder is linked in.
#pragma once
#include <stdint.h>
#include <stddef.h>

#define PNG_IMAGE_VERSION 1
#define PNG_FORMAT_RGBA 7

typedef struct png_image {
    uint32_t version;
    uint32_t width, height;
    uint32_t format;
    uint32_t flags;
    uint32_t colormap_entries;
    uint32_t warning_or_error;
    char message[64];
} png_image;

#define PNG_IMAGE_SIZE(image) ((size_t)(image).width * (size_t)(image).height * 4u)

int png_image_begin_read_from_memory(png_image *image, const void *memory, size_t size);
int png_image_finish_read(png_image *image, const void *background, void *buffer, int row_stride, void *colormap);
void png_image_free(png_image *image);
