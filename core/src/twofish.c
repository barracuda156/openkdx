#include "twofish.h"

#include <string.h>

static const uint8_t qt[2][4][16] = {
  {
    {0x8, 0x1, 0x7, 0xD, 0x6, 0xF, 0x3, 0x2, 0x0, 0xB, 0x5, 0x9, 0xE, 0xC, 0xA, 0x4},
    {0xE, 0xC, 0xB, 0x8, 0x1, 0x2, 0x3, 0x5, 0xF, 0x4, 0xA, 0x6, 0x7, 0x0, 0x9, 0xD},
    {0xB, 0xA, 0x5, 0xE, 0x6, 0xD, 0x9, 0x0, 0xC, 0x8, 0xF, 0x3, 0x2, 0x4, 0x7, 0x1},
    {0xD, 0x7, 0xF, 0x4, 0x1, 0x2, 0x6, 0xE, 0x9, 0xB, 0x3, 0x0, 0x8, 0x5, 0xC, 0xA},
  },
  {
    {0x2, 0x8, 0xB, 0xD, 0xF, 0x7, 0x6, 0xE, 0x3, 0x1, 0x9, 0x4, 0x0, 0xA, 0xC, 0x5},
    {0x1, 0xE, 0x2, 0xB, 0x4, 0xC, 0x3, 0x7, 0x6, 0xD, 0xA, 0x5, 0xF, 0x9, 0x0, 0x8},
    {0x4, 0xC, 0x7, 0x5, 0x1, 0x6, 0x9, 0xA, 0x0, 0xE, 0xD, 0x8, 0x2, 0xB, 0x3, 0xF},
    {0xB, 0x9, 0x5, 0x1, 0xC, 0x3, 0xD, 0xE, 0x6, 0x4, 0x7, 0xF, 0x2, 0x0, 0x8, 0xA},
  },
};

static const uint8_t qord[4][5] = {
  {1, 1, 0, 0, 1},
  {0, 1, 1, 0, 0},
  {0, 0, 0, 1, 1},
  {1, 0, 1, 1, 0},
};

static const uint8_t rs[4][8] = {
  {0x01, 0xA4, 0x55, 0x87, 0x5A, 0x58, 0xDB, 0x9E},
  {0xA4, 0x56, 0x82, 0xF3, 0x1E, 0xC6, 0x68, 0xE5},
  {0x02, 0xA1, 0xFC, 0xC1, 0x47, 0xAE, 0x3D, 0x19},
  {0xA4, 0x55, 0x87, 0x5A, 0x58, 0xDB, 0x9E, 0x03},
};

#define MDS_POLY 0x69
#define RS_POLY 0x4D

#define ROL(x, n) (((x) << (n)) | ((x) >> (32 - (n))))
#define ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))

/* A plain memset of a dead object is removed by the optimiser. */
static void wipe(void *p, size_t n) {
  volatile uint8_t *v = (volatile uint8_t *)p;
  while (n--) *v++ = 0;
}

static uint8_t gf_mult(uint8_t a, uint8_t b, uint8_t p) {
  uint8_t r = 0;
  while (a) {
    if (a & 1) r ^= b;
    a >>= 1;
    b = (b & 0x80) ? (uint8_t)((b << 1) ^ p) : (uint8_t)(b << 1);
  }
  return r;
}

static uint8_t q_perm(int i, uint8_t x) {
  uint8_t a0 = x >> 4, b0 = x & 15;
  uint8_t a1 = a0 ^ b0;
  uint8_t b1 = (a0 ^ ((b0 >> 1) | (b0 << 3)) ^ (a0 << 3)) & 15;
  uint8_t a2 = qt[i][0][a1], b2 = qt[i][1][b1];
  uint8_t a3 = a2 ^ b2;
  uint8_t b3 = (a2 ^ ((b2 >> 1) | (b2 << 3)) ^ (a2 << 3)) & 15;
  uint8_t a4 = qt[i][2][a3], b4 = qt[i][3][b3];
  return (uint8_t)((b4 << 4) | a4);
}

static uint32_t mds_col(int col, uint8_t x) {
  uint8_t x5b = gf_mult(x, 0x5B, MDS_POLY), xef = gf_mult(x, 0xEF, MDS_POLY);
  uint8_t b[4];
  switch (col) {
  case 0: b[0] = x;   b[1] = x5b; b[2] = xef; b[3] = xef; break;
  case 1: b[0] = xef; b[1] = xef; b[2] = x5b; b[3] = x;   break;
  case 2: b[0] = x5b; b[1] = xef; b[2] = x;   b[3] = xef; break;
  default: b[0] = x5b; b[1] = x;  b[2] = xef; b[3] = x5b; break;
  }
  return (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 |
         (uint32_t)b[3] << 24;
}

static uint8_t chain(uint8_t q[2][256], int y, uint8_t v, const uint8_t *l,
                     int k) {
  int start = 4 - k, z;
  uint8_t g = q[qord[y][start]][v];
  for (z = start + 1; z < 5; z++) {
    g ^= l[4 * (z - start - 1) + y];
    g = q[qord[y][z]][g];
  }
  return g;
}

static uint32_t h(uint8_t q[2][256], uint8_t v, const uint8_t *l, int k) {
  uint32_t r = 0;
  int y;
  for (y = 0; y < 4; y++) r ^= mds_col(y, chain(q, y, v, l, k));
  return r;
}

int kdx_twofish_setkey(kdx_twofish_ctx *ctx, const uint8_t *key, size_t len) {
  uint8_t q[2][256], me[16], mo[16], sb[16];
  int k, i, j, y, v;

  if (len != 16 && len != 24 && len != 32) return -1;
  k = (int)(len / 8);

  for (i = 0; i < 2; i++)
    for (v = 0; v < 256; v++) q[i][v] = q_perm(i, (uint8_t)v);

  for (i = 0; i < k; i++) {
    memcpy(me + 4 * i, key + 4 * (2 * (k - 1 - i)), 4);
    memcpy(mo + 4 * i, key + 4 * (2 * (k - 1 - i) + 1), 4);
  }

  for (i = 0; i < 20; i++) {
    uint32_t a = h(q, (uint8_t)(2 * i), me, k);
    uint32_t b = h(q, (uint8_t)(2 * i + 1), mo, k);
    b = ROL(b, 8);
    ctx->k[2 * i] = a + b;
    ctx->k[2 * i + 1] = ROL(a + 2 * b, 9);
  }

  for (i = 0; i < k; i++)
    for (j = 0; j < 4; j++) {
      uint8_t r = 0;
      for (v = 0; v < 8; v++) r ^= gf_mult(key[8 * i + v], rs[j][v], RS_POLY);
      sb[4 * i + j] = r;
    }

  for (y = 0; y < 4; y++)
    for (v = 0; v < 256; v++)
      ctx->s[y][v] = mds_col(y, chain(q, y, (uint8_t)v, sb, k));

  wipe(q, sizeof q);
  wipe(me, sizeof me);
  wipe(mo, sizeof mo);
  wipe(sb, sizeof sb);
  return 0;
}

void kdx_twofish_wipe(kdx_twofish_ctx *ctx) { wipe(ctx, sizeof *ctx); }

static inline uint32_t ld(const uint8_t *p) {
  return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 |
         (uint32_t)p[3] << 24;
}

static inline void st(uint8_t *p, uint32_t v) {
  p[0] = (uint8_t)v;
  p[1] = (uint8_t)(v >> 8);
  p[2] = (uint8_t)(v >> 16);
  p[3] = (uint8_t)(v >> 24);
}

#define G0(x) (s0[(x) & 0xFF] ^ s1[((x) >> 8) & 0xFF] ^ \
               s2[((x) >> 16) & 0xFF] ^ s3[(x) >> 24])
#define G1(x) (s0[(x) >> 24] ^ s1[(x) & 0xFF] ^ \
               s2[((x) >> 8) & 0xFF] ^ s3[((x) >> 16) & 0xFF])

void kdx_twofish_encrypt(const kdx_twofish_ctx *ctx, uint8_t *dst,
                         const uint8_t *src, size_t blocks) {
  const uint32_t *s0 = ctx->s[0], *s1 = ctx->s[1], *s2 = ctx->s[2],
                 *s3 = ctx->s[3], *kk = ctx->k;
  for (; blocks; blocks--, src += 16, dst += 16) {
    uint32_t a = ld(src) ^ kk[0], b = ld(src + 4) ^ kk[1];
    uint32_t c = ld(src + 8) ^ kk[2], d = ld(src + 12) ^ kk[3];
    const uint32_t *rk = kk + 8;
    int r;
    for (r = 0; r < 8; r++, rk += 4) {
      uint32_t t1 = G1(b), t0 = G0(a) + t1;
      c = ROR(c ^ (t0 + rk[0]), 1);
      d = ROL(d, 1) ^ (t1 + t0 + rk[1]);
      t1 = G1(d);
      t0 = G0(c) + t1;
      a = ROR(a ^ (t0 + rk[2]), 1);
      b = ROL(b, 1) ^ (t1 + t0 + rk[3]);
    }
    st(dst, c ^ kk[4]);
    st(dst + 4, d ^ kk[5]);
    st(dst + 8, a ^ kk[6]);
    st(dst + 12, b ^ kk[7]);
  }
}

void kdx_twofish_decrypt(const kdx_twofish_ctx *ctx, uint8_t *dst,
                         const uint8_t *src, size_t blocks) {
  const uint32_t *s0 = ctx->s[0], *s1 = ctx->s[1], *s2 = ctx->s[2],
                 *s3 = ctx->s[3], *kk = ctx->k;
  for (; blocks; blocks--, src += 16, dst += 16) {
    uint32_t c0 = ld(src + 8) ^ kk[6], c1 = ld(src + 12) ^ kk[7];
    uint32_t c2 = ld(src) ^ kk[4], c3 = ld(src + 4) ^ kk[5];
    const uint32_t *rk = kk + 8 + 28;
    int r;
    for (r = 0; r < 8; r++, rk -= 4) {
      uint32_t t1 = G1(c3), t0 = G0(c2) + t1;
      c0 = ROL(c0, 1) ^ (t0 + rk[2]);
      c1 = ROR(c1 ^ (t1 + t0 + rk[3]), 1);
      t1 = G1(c1);
      t0 = G0(c0) + t1;
      c2 = ROL(c2, 1) ^ (t0 + rk[0]);
      c3 = ROR(c3 ^ (t1 + t0 + rk[1]), 1);
    }
    st(dst, c0 ^ kk[0]);
    st(dst + 4, c1 ^ kk[1]);
    st(dst + 8, c2 ^ kk[2]);
    st(dst + 12, c3 ^ kk[3]);
  }
}
