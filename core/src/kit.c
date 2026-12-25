#include "kit.h"
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

void diagnostic(const char *s) { fprintf(stderr, "%s\n", s); }
void drop(Bytes *buf) { free(buf->data); *buf = (Bytes){0}; }

int read_bytes(const char *file, size_t max, Bytes *value) {
  struct stat st;
  Bytes b = {0};
  int fd = open(file, O_RDONLY | O_NOFOLLOW | O_NONBLOCK);
  int ok = 0;
  char extra;
  if (fd < 0) return 0;
  if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_size < 0 ||
      (uintmax_t)st.st_size > max || !(b.data = malloc((size_t)st.st_size + 1))) goto end;
  while (b.len < (size_t)st.st_size) {
    ssize_t got = read(fd, b.data + b.len, (size_t)st.st_size - b.len);
    if (got < 0 && errno == EINTR) continue;
    if (got <= 0) goto end;
    b.len += (size_t)got;
  }
  if (read(fd, &extra, 1) != 0) goto end;
  b.data[b.len] = 0;
  *value = b;
  ok = 1;
end:
  if (!ok) drop(&b);
  close(fd);
  return ok;
}

int write_fresh(const char *file, Bytes data) {
  int fd = open(file, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
  size_t at = 0;
  if (fd < 0) return 0;
  while (at < data.len) {
    ssize_t n = write(fd, data.data + at, data.len - at);
    if (n < 0 && errno == EINTR) continue;
    if (n <= 0) break;
    at += (size_t)n;
  }
  if (!close(fd) && at == data.len) return 1;
  unlink(file);
  return 0;
}

StoreHash digest(Bytes data) {
  Sha256 h;
  StoreHash result;
  sha_init(&h);
  sha_update(&h, data.data, data.len);
  sha_finish(&h, &result);
  return result;
}

int matches(const char *file, StoreHash hash, size_t cap) {
  Bytes b = {0};
  int ok = read_bytes(file, cap, &b) && !strcmp(digest(b).tag, hash.tag);
  drop(&b);
  return ok;
}

int join_path(char *dst, const char *dir, const char *leaf) {
  int n = snprintf(dst, PATH_LIMIT, "%s/%s", dir, leaf);
  return n > 0 && n < PATH_LIMIT;
}

/* Refuse a relative base, and one too long to leave room for the files
   inside: macOS allows 1024 bytes for a whole path. Never shorten a base. */
static int private_in(char *dst, const char *base, const char *name) {
  size_t n=base && *base=='/' ? strlen(base) : 0;
  int size;
  if (!n) return 0;
  while (n && base[n-1]=='/') --n;
  if (n>512) return 0;
  size=snprintf(dst,PATH_LIMIT,"%.*s/%s.XXXXXXXX",(int)n,base,name);
  if (size>0 && size<PATH_LIMIT && mkdtemp(dst)) return 1;
  dst[0]=0;
  return 0;
}
/* dst holds PATH_LIMIT bytes and is empty after a failure. */
int private_folder(char *dst, const char *name) {
  return private_in(dst,getenv("TMPDIR"),name) || private_in(dst,"/tmp",name);
}

int safe_path(const char *path) {
  const char *p = path;
  if (!p || !*p || *p == '/' || strlen(p) >= PATH_LIMIT) return 0;
  while (*p) {
    size_t n = strcspn(p, "/");
    if (!n || (n == 1 && p[0] == '.') || (n == 2 && !memcmp(p,"..",2)) ||
        (n == 4 && !memcmp(p,".git",4))) return 0;
    for (size_t i = 0; i < n; ++i)
      if ((unsigned char)p[i] < 32 || p[i] == '\\') return 0;
    p += n;
    if (*p && !*++p) return 0;
  }
  return 1;
}

void quoted(FILE *out, const char *s) {
  fputc('"',out);
  for (; *s; ++s) {
    unsigned char c = (unsigned char)*s;
    if (c == '"' || c == '\\') fputc('\\',out);
    if (c < 32) fprintf(out,"\\u%04x",c);
    else fputc(c,out);
  }
  fputc('"',out);
}

int decimal(const char *s, unsigned *out) {
  unsigned v = 0;
  if (!s || !*s) return 0;
  for (; *s; ++s) {
    unsigned d = (unsigned)(*s - '0');
    if (d > 9 || v > (UINT_MAX - d)/10) return 0;
    v = v * 10 + d;
  }
  *out = v;
  return 1;
}

static int extract(const Json *j, JsonKind kind, char *dst, size_t size) {
  if (!j || j->kind != kind || j->value.size >= size ||
      memchr(j->value.data, 0, j->value.size)) return 0;
  memcpy(dst, j->value.data, j->value.size);
  dst[j->value.size] = 0;
  return 1;
}
int jtext(const Json *j, char *dst, size_t size) { return extract(j, JSON_STRING,dst,size); }
int juint(const Json *j, unsigned *out) {
  char buf[16];
  return extract(j,JSON_INTEGER,buf,sizeof buf) && decimal(buf,out);
}
int literal(const Json *j, const char *what) {
  return j && j->kind == JSON_LITERAL && j->value.size == strlen(what) &&
         !memcmp(j->value.data,what,j->value.size);
}
int list_size(const Json *j) {
  int n = 0;
  if (!j || j->kind != JSON_ARRAY) return -1;
  for (const Json *c=j->first; c; c=c->next) ++n;
  return n;
}
int name_ok(const char *s) {
  if (!s || (!isalpha((unsigned char)*s) && *s != '_')) return 0;
  for (++s; *s; ++s) if (!isalnum((unsigned char)*s) && *s != '_') return 0;
  return 1;
}
