/* SHA-256, the content identifier for store format 1. */
#ifndef REPAIR_STORE_HASH_H
#define REPAIR_STORE_HASH_H

#include <stdint.h>
#include <stddef.h>

#define HASH_CHARS 71u
typedef struct { char tag[HASH_CHARS + 1]; } StoreHash;
typedef struct {
  uint32_t state[8];
  unsigned char block[64];
  uint64_t bytes;
} Sha256;

void sha_init(Sha256 *h);
int sha_update(Sha256 *h, const void *data, size_t size);
void sha_finish(Sha256 *h, StoreHash *out);
int valid_hash(const char *s);

#endif
