// libpng simplified-API stub: no plain PNG decoding on Switch (CgBI PNGs go through cgbi.c).
#include <png.h>

int png_image_begin_read_from_memory(png_image *image, const void *memory, size_t size) {
    (void)memory;
    (void)size;
    if (image) image->warning_or_error = 1;
    return 0;
}
int png_image_finish_read(png_image *image, const void *background, void *buffer, int row_stride, void *colormap) {
    (void)image;
    (void)background;
    (void)buffer;
    (void)row_stride;
    (void)colormap;
    return 0;
}
void png_image_free(png_image *image) { (void)image; }
