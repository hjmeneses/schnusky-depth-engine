#include "depth-png.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>
#include <util/bmem.h>
#include <util/dstr.h>
#include <util/platform.h>

static void put32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)(v >> 24);
	p[1] = (uint8_t)(v >> 16);
	p[2] = (uint8_t)(v >> 8);
	p[3] = (uint8_t)v;
}

static bool chunk(FILE *f, const char *type, const uint8_t *data, uint32_t len)
{
	uint8_t hdr[8];
	put32(hdr, len);
	memcpy(hdr + 4, type, 4);
	uLong crc = crc32(0, hdr + 4, 4);
	if (len)
		crc = crc32(crc, data, len);
	uint8_t tail[4];
	put32(tail, (uint32_t)crc);
	return fwrite(hdr, 1, 8, f) == 8 && (!len || fwrite(data, 1, len, f) == len) && fwrite(tail, 1, 4, f) == 4;
}

bool depth_png_write(const char *path, const float *depth, uint32_t w, uint32_t h)
{
	/* Filas con el byte de filtro 0 delante */
	size_t row = (size_t)w * 4 + 1;
	size_t raw_len = row * h;
	uint8_t *raw = bmalloc(raw_len);
	for (uint32_t y = 0; y < h; y++) {
		uint8_t *r = raw + row * y;
		r[0] = 0;
		for (uint32_t x = 0; x < w; x++) {
			float d = depth[(size_t)y * w + x];
			d = d < 0.0f ? 0.0f : (d > 1.0f ? 1.0f : d);
			uint32_t d16 = (uint32_t)lroundf(d * 65535.0f);
			uint8_t *p = r + 1 + x * 4;
			p[0] = (uint8_t)(d16 >> 8);
			p[1] = (uint8_t)(d16 & 0xFF);
			p[2] = 0;
			p[3] = 255;
		}
	}
	uLongf z_len = compressBound((uLong)raw_len);
	uint8_t *z = bmalloc(z_len);
	bool ok = compress2(z, &z_len, raw, (uLong)raw_len, 6) == Z_OK;
	bfree(raw);

	struct dstr tmp = {0};
	dstr_printf(&tmp, "%s.tmp", path);
	FILE *f = ok ? os_fopen(tmp.array, "wb") : NULL;
	if (f) {
		static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
		uint8_t ihdr[13];
		put32(ihdr, w);
		put32(ihdr + 4, h);
		ihdr[8] = 8;  /* bits por canal */
		ihdr[9] = 6;  /* RGBA */
		ihdr[10] = 0; /* deflate */
		ihdr[11] = 0; /* filtro adaptativo */
		ihdr[12] = 0; /* sin entrelazado */
		ok = fwrite(sig, 1, 8, f) == 8 && chunk(f, "IHDR", ihdr, 13) && chunk(f, "IDAT", z, (uint32_t)z_len) &&
		     chunk(f, "IEND", NULL, 0);
		ok = (fclose(f) == 0) && ok;
		if (ok) {
			os_unlink(path);
			ok = os_rename(tmp.array, path) == 0;
		}
		if (!ok)
			os_unlink(tmp.array);
	} else {
		ok = false;
	}
	dstr_free(&tmp);
	bfree(z);
	return ok;
}

bool depth_png_size(const char *path, uint32_t *w, uint32_t *h)
{
	FILE *f = os_fopen(path, "rb");
	if (!f)
		return false;
	uint8_t b[24];
	bool ok = fread(b, 1, 24, f) == 24 && b[0] == 0x89 && b[1] == 'P' && memcmp(b + 12, "IHDR", 4) == 0;
	fclose(f);
	if (ok) {
		*w = (uint32_t)b[16] << 24 | (uint32_t)b[17] << 16 | (uint32_t)b[18] << 8 | b[19];
		*h = (uint32_t)b[20] << 24 | (uint32_t)b[21] << 16 | (uint32_t)b[22] << 8 | b[23];
	}
	return ok;
}
