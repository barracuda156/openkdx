#ifndef KDX_TWOFISH_CORE_H
#define KDX_TWOFISH_CORE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Twofish from the specification. dst == src is allowed, partial overlap is
   not. A context is read-only after setkey. */
typedef struct {
  uint32_t k[40];
  uint32_t s[4][256];
} kdx_twofish_ctx;

int kdx_twofish_setkey(kdx_twofish_ctx *ctx, const uint8_t *key, size_t len);
void kdx_twofish_encrypt(const kdx_twofish_ctx *ctx, uint8_t *dst,
                         const uint8_t *src, size_t blocks);
void kdx_twofish_decrypt(const kdx_twofish_ctx *ctx, uint8_t *dst,
                         const uint8_t *src, size_t blocks);
void kdx_twofish_wipe(kdx_twofish_ctx *ctx);

#ifdef __cplusplus
}
#endif

#endif
