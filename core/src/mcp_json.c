/* Strict JSON for the stdio transport. Decoding a string in place never
   grows it. Lengths keep escaped NUL distinct from the end of the string. */
#include <string.h>
#include "mcp.h"

static int equal(Slice a, Slice b) {
  return a.size == b.size && !memcmp(a.data, b.data, a.size);
}

Json *mcp_field(const Json *object, const char *key) {
  Slice name = {(char *)key, strlen(key)};
  Json *child;
  if (!object || object->kind != JSON_OBJECT) return NULL;
  for (child = object->first; child; child = child->next)
    if (equal(child->key, name)) return child;
  return NULL;
}

int mcp_string(const Json *value, const char *text) {
  Slice want = {(char *)text, strlen(text)};
  return value && value->kind == JSON_STRING && equal(value->value, want);
}

static int take(JsonFrame *f, char c) {
  if (f->at == f->end || *f->at != c) return 0;
  f->at++;
  return 1;
}

static void space(JsonFrame *f) {
  while (take(f, ' ') || take(f, '\t') || take(f, '\r') || take(f, '\n')) {}
}

static int hex4(JsonFrame *f, unsigned *value) {
  unsigned n = 0, i;
  if (f->end - f->at < 4) return 0;
  for (i = 0; i < 4; i++) {
    unsigned c = (unsigned char)*f->at++;
    if (c >= '0' && c <= '9') n = n * 16 + c - '0';
    else if (c >= 'a' && c <= 'f') n = n * 16 + c - 'a' + 10;
    else if (c >= 'A' && c <= 'F') n = n * 16 + c - 'A' + 10;
    else return 0;
  }
  *value = n;
  return 1;
}

static int escape(JsonFrame *f, unsigned *code) {
  unsigned a, b;
  if (f->at == f->end) return 0;
  switch (*f->at++) {
    case '"': case '\\': case '/': *code = (unsigned char)f->at[-1]; return 1;
    case 'b': *code = 8; return 1;
    case 'f': *code = 12; return 1;
    case 'n': *code = 10; return 1;
    case 'r': *code = 13; return 1;
    case 't': *code = 9; return 1;
    case 'u':
      if (!hex4(f, &a)) return 0;
      if (a >= 0xd800 && a <= 0xdfff) {
        if (a > 0xdbff || !take(f, '\\') || !take(f, 'u') ||
            !hex4(f, &b) || b < 0xdc00 || b > 0xdfff) return 0;
        a = 0x10000 + (a - 0xd800) * 1024 + (b - 0xdc00);
      }
      *code = a;
      return 1;
    default: return 0;
  }
}

static int scalar(JsonFrame *f, unsigned *code) {
  unsigned n, min, c = (unsigned char)*f->at++;
  if (c == '\\') return escape(f, code);
  if (c < 32) return 0;
  if (c < 128) { *code = c; return 1; }
  if (c < 0xc2 || c > 0xf4) return 0;
  if (c < 0xe0) { n = 1; min = 128; c &= 31; }
  else if (c < 0xf0) { n = 2; min = 2048; c &= 15; }
  else { n = 3; min = 65536; c &= 7; }
  for (; n; n--) {
    unsigned tail;
    if (f->at == f->end) return 0;
    tail = (unsigned char)*f->at++;
    if ((tail & 192) != 128) return 0;
    c = c * 64 + (tail & 63);
  }
  if (c < min || c > 0x10ffff || (c >= 0xd800 && c <= 0xdfff)) return 0;
  *code = c;
  return 1;
}

static int string(JsonFrame *f, Slice *s) {
  unsigned char *write;
  if (!take(f, '"')) return 0;
  s->data = f->at;
  write = (unsigned char *)s->data;
  while (f->at < f->end && *f->at != '"') {
    unsigned c;
    if (!scalar(f, &c)) return 0;
    if (c < 128) *write++ = (unsigned char)c;
    else {
      if (c < 2048) *write++ = 192 | (c >> 6);
      else {
        if (c < 65536) *write++ = 224 | (c >> 12);
        else {
          *write++ = 240 | (c >> 18);
          *write++ = 128 | ((c >> 12) & 63);
        }
        *write++ = 128 | ((c >> 6) & 63);
      }
      *write++ = 128 | (c & 63);
    }
  }
  if (!take(f, '"')) return 0;
  s->size = (size_t)((char *)write - s->data);
  *write = 0;
  return 1;
}

static int digits(JsonFrame *f) {
  char *start = f->at;
  while (f->at != f->end && *f->at >= '0' && *f->at <= '9') f->at++;
  return f->at != start;
}

static int number(JsonFrame *f, Json *v) {
  char *start = f->at;
  take(f, '-');
  if (!take(f, '0') && !digits(f)) return 0;
  v->kind = JSON_INTEGER;
  if (take(f, '.')) {
    v->kind = JSON_NUMBER;
    if (!digits(f)) return 0;
  }
  if (take(f, 'e') || take(f, 'E')) {
    v->kind = JSON_NUMBER;
    if (!take(f, '+')) take(f, '-');
    if (!digits(f)) return 0;
  }
  v->value.data = start;
  v->value.size = (size_t)(f->at - start);
  return 1;
}

static int literal(JsonFrame *f, const char *text) {
  size_t n = strlen(text);
  if ((size_t)(f->end - f->at) < n || memcmp(f->at, text, n)) return 0;
  f->at += n;
  return 1;
}

static Json *value(JsonFrame *f, unsigned depth) {
  Json *v, **tail;
  char *start;
  char close;
  if (depth > 32 || f->used == sizeof f->nodes / sizeof *f->nodes) return NULL;
  v = &f->nodes[f->used++];
  memset(v, 0, sizeof *v);
  space(f);
  start = f->at;
  if (take(f, '{')) { v->kind = JSON_OBJECT; close = '}'; }
  else if (take(f, '[')) { v->kind = JSON_ARRAY; close = ']'; }
  else if (f->at != f->end && *f->at == '"') {
    v->kind = JSON_STRING;
    return string(f, &v->value) ? v : NULL;
  } else if (literal(f, "true") || literal(f, "false") || literal(f, "null")) {
    v->kind = JSON_LITERAL;
    v->value.data = start;
    v->value.size = (size_t)(f->at - start);
    return v;
  } else return number(f, v) ? v : NULL;

  space(f);
  if (take(f, close)) return v;
  tail = &v->first;
  do {
    Json *child;
    Slice key = {0};
    if (v->kind == JSON_OBJECT) {
      space(f);
      if (!string(f, &key)) return NULL;
      for (child = v->first; child; child = child->next)
        if (equal(child->key, key)) return NULL;
      space(f);
      if (!take(f, ':')) return NULL;
    }
    child = value(f, depth + 1);
    if (!child) return NULL;
    child->key = key;
    *tail = child;
    tail = &child->next;
    space(f);
  } while (take(f, ','));
  return take(f, close) ? v : NULL;
}

Json *mcp_parse(JsonFrame *frame, char *line, size_t length) {
  Json *root;
  frame->at = line;
  frame->end = line + length;
  frame->used = 0;
  root = value(frame, 1);
  space(frame);
  return frame->at == frame->end ? root : NULL;
}
