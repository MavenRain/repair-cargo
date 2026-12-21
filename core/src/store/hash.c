/* FIPS 180-4, sections 4.1.2, 5 and 6.2. Word sums are modulo 2^32. */
#include "store/hash.h"
#include <string.h>

static uint32_t ror(uint32_t x, unsigned n) {
  return (x >> n) | (x << (32u - n));
}

static void compress(Sha256 *h) {
  static const uint32_t k[64] = {
    0x428a2f98u,0x71374491u,0xb5c0fbcfu,0xe9b5dba5u,0x3956c25bu,0x59f111f1u,0x923f82a4u,0xab1c5ed5u,
    0xd807aa98u,0x12835b01u,0x243185beu,0x550c7dc3u,0x72be5d74u,0x80deb1feu,0x9bdc06a7u,0xc19bf174u,
    0xe49b69c1u,0xefbe4786u,0x0fc19dc6u,0x240ca1ccu,0x2de92c6fu,0x4a7484aau,0x5cb0a9dcu,0x76f988dau,
    0x983e5152u,0xa831c66du,0xb00327c8u,0xbf597fc7u,0xc6e00bf3u,0xd5a79147u,0x06ca6351u,0x14292967u,
    0x27b70a85u,0x2e1b2138u,0x4d2c6dfcu,0x53380d13u,0x650a7354u,0x766a0abbu,0x81c2c92eu,0x92722c85u,
    0xa2bfe8a1u,0xa81a664bu,0xc24b8b70u,0xc76c51a3u,0xd192e819u,0xd6990624u,0xf40e3585u,0x106aa070u,
    0x19a4c116u,0x1e376c08u,0x2748774cu,0x34b0bcb5u,0x391c0cb3u,0x4ed8aa4au,0x5b9cca4fu,0x682e6ff3u,
    0x748f82eeu,0x78a5636fu,0x84c87814u,0x8cc70208u,0x90befffau,0xa4506cebu,0xbef9a3f7u,0xc67178f2u
  };
  uint32_t w[64], a = h->state[0], b = h->state[1], c = h->state[2], d = h->state[3];
  uint32_t e = h->state[4], f = h->state[5], g = h->state[6], z = h->state[7];
  unsigned i;
  for (i = 0; i < 16; i++) {
    const unsigned char *p = h->block + i * 4;
    w[i] = (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
  }
  for (i = 16; i < 64; i++) {
    uint32_t x = w[i - 15], y = w[i - 2];
    w[i] = (ror(x,7) ^ ror(x,18) ^ (x >> 3)) + w[i - 16] +
           (ror(y,17) ^ ror(y,19) ^ (y >> 10)) + w[i - 7];
  }
  for (i = 0; i < 64; i++) {
    uint32_t t = z + (ror(e,6) ^ ror(e,11) ^ ror(e,25)) +
                 ((e & f) ^ (~e & g)) + k[i] + w[i];
    uint32_t u = (ror(a,2) ^ ror(a,13) ^ ror(a,22)) + ((a & b) ^ (a & c) ^ (b & c));
    z = g; g = f; f = e; e = d + t;
    d = c; c = b; b = a; a = t + u;
  }
  h->state[0] += a; h->state[1] += b; h->state[2] += c; h->state[3] += d;
  h->state[4] += e; h->state[5] += f; h->state[6] += g; h->state[7] += z;
}

void sha_init(Sha256 *h) {
  static const uint32_t start[8] = {
    0x6a09e667u,0xbb67ae85u,0x3c6ef372u,0xa54ff53au,
    0x510e527fu,0x9b05688cu,0x1f83d9abu,0x5be0cd19u
  };
  memcpy(h->state, start, sizeof start);
  h->bytes = 0;
}

int sha_update(Sha256 *h, const void *data, size_t size) {
  const unsigned char *p = data;
  if (size > (UINT64_MAX >> 3) - h->bytes || (size && !data)) return 0;
  while (size) {
    size_t offset = (size_t)(h->bytes & 63u);
    size_t n = size < 64u - offset ? size : 64u - offset;
    memcpy(h->block + offset, p, n);
    p += n;
    h->bytes += n;
    size -= n;
    if (offset + n == 64) compress(h);
  }
  return 1;
}

void sha_finish(Sha256 *h, StoreHash *out) {
  static const char digits[] = "0123456789abcdef";
  unsigned i, pos = (unsigned)(h->bytes & 63u);
  uint64_t bits = h->bytes << 3;
  h->block[pos++] = 128;
  if (pos > 56) {
    memset(h->block + pos, 0, 64u - pos);
    compress(h);
    pos = 0;
  }
  memset(h->block + pos, 0, 56u - pos);
  for (i = 0; i < 8; i++) h->block[63u - i] = (unsigned char)(bits >> (i * 8));
  compress(h);
  memcpy(out->tag, "sha256:", 7);
  for (i = 0; i < 64; i++)
    out->tag[7 + i] = digits[(h->state[i / 8] >> (28u - i % 8 * 4)) & 15u];
  out->tag[HASH_CHARS] = 0;
}

int valid_hash(const char *s) {
  return s && strlen(s) == HASH_CHARS && memcmp(s, "sha256:", 7) == 0 &&
         strspn(s + 7, "0123456789abcdef") == 64;
}
