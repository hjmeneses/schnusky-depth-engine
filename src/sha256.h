/* SHA-256 (FIPS 180-4), para las claves de caché del Depth Contract (§8). */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

struct sha256_ctx {
	uint32_t h[8];
	uint64_t len;
	uint8_t buf[64];
	size_t fill;
};

void sha256_init(struct sha256_ctx *c);
void sha256_update(struct sha256_ctx *c, const void *data, size_t n);
/* hex: 65 bytes (64 dígitos en minúsculas + NUL) */
void sha256_final_hex(struct sha256_ctx *c, char hex[65]);
/* SHA-256 de un archivo completo; false si no se pudo leer */
bool sha256_file_hex(const char *path, char hex[65]);

#ifdef __cplusplus
}
#endif
