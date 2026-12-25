#ifndef REPAIR_KIT_H
#define REPAIR_KIT_H
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "mcp.h"
#include "store/hash.h"

enum { SOURCE_MAX = 262144, REPORT_MAX = 4194304, PATH_LIMIT = 4096 };
typedef struct { char *data; size_t len; } Bytes;
typedef struct { Bytes out, err; int code; } Child;
typedef struct {
  const char *dir;
  const char *const *argv;
  unsigned seconds;
  size_t cap;
  const char *target_dir;
} Command;

int read_bytes(const char *file, size_t max, Bytes *value);
int write_fresh(const char *file, Bytes data);
void drop(Bytes *buf);
StoreHash digest(Bytes data);
int matches(const char *file, StoreHash hash, size_t cap);
int join_path(char *dst, const char *dir, const char *leaf);
int private_folder(char *dst, const char *name);
int safe_path(const char *path);
void quoted(FILE *out, const char *s);
void diagnostic(const char *s);
int decimal(const char *s, unsigned *out);
int juint(const Json *j, unsigned *out);
int jtext(const Json *j, char *dst, size_t size);
int literal(const Json *j, const char *what);
int list_size(const Json *j);
int name_ok(const char *s);
int run_process(const Command *spec, Child *child);
int run_input(const Command *spec, Child *child, const char *input);
void child_drop(Child *child);
int checked_laws(Bytes src, unsigned min_laws);
#define field mcp_field
#define equals mcp_string
#endif
