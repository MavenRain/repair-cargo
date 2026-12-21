#ifndef TEST_HELPERS_H
#define TEST_HELPERS_H
#include "kit.h"
#include <unistd.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr,"%s:%d failed %s\n",__FILE__,__LINE__,#x); exit(1); } } while (0)
static Child response;
static JsonFrame parsed;
static char temp_root[]="build/check-XXXXXXXX";
static const char *tool;

static inline void begin(const char *binary) {
  tool=binary;
  CHECK(mkdtemp(temp_root));
}
static inline void file_at(char *dst,const char *name) {
  CHECK(join_path(dst,temp_root,name));
}
static inline void execute(const char *const *args, int want) {
  Command cmd={NULL,args,120,REPORT_MAX,NULL};
  child_drop(&response);
  CHECK(run_process(&cmd,&response));
  if (response.code!=want) {
    fprintf(stderr,"%s expected %d got %d\n%.600s\n%.500s\n",args[0],want,response.code,
            response.err.data,response.out.data);
    exit(1);
  }
}
static inline Json *result(const char *const *args,int want) {
  execute(args,want);
  Json *j=mcp_parse(&parsed,response.out.data,response.out.len);
  CHECK(j && j->kind==JSON_OBJECT);
  return j;
}
static inline int is_number(Json *j,unsigned want) {
  unsigned n;
  return juint(j,&n) && n==want;
}
static inline void save_text(const char *path,const char *s) {
  CHECK(write_fresh(path,(Bytes){(char *)s,strlen(s)}));
}
static inline void finish(const char *label) {
  child_drop(&response);
  printf("%s checks passed (%s)\n",label,temp_root);
}
#endif
