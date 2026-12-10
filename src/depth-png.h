/* PNG del Depth Contract v1 (§4): RGBA de 8 bits, sin chunks de color. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Escribe depth (0..1, 1 = cerca), w×h, empaquetado en RG16 con A = 255. Escribe a <path>.tmp y
 * renombra, para que nadie lea un archivo a medias. */
bool depth_png_write(const char *path, const float *depth, uint32_t w, uint32_t h);

/* Lee el tamaño de un PNG desde su IHDR, sin decodificarlo */
bool depth_png_size(const char *path, uint32_t *w, uint32_t *h);

#ifdef __cplusplus
}
#endif
