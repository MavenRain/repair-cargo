/* One bounded JSON tree per stdio frame. Slices point into the frame. */
#ifndef REPAIR_MCP_H
#define REPAIR_MCP_H

#include <stdio.h>

typedef struct {
  char *data;
  size_t size;
} Slice;

typedef enum {
  JSON_OBJECT, JSON_ARRAY, JSON_STRING, JSON_INTEGER, JSON_NUMBER, JSON_LITERAL
} JsonKind;

typedef struct Json Json;
struct Json {
  JsonKind kind;
  Slice key, value;
  Json *first, *next;
};

typedef struct {
  Json nodes[2048];
  size_t used;
  char *at, *end;
} JsonFrame;

Json *mcp_parse(JsonFrame *frame, char *line, size_t length);
Json *mcp_field(const Json *object, const char *key);
int mcp_string(const Json *value, const char *text);
int mcp_serve(FILE *in, FILE *out);

#endif
