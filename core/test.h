#ifndef TEST_HELPERS_H
#define TEST_HELPERS_H
#include "kit.h"
#include <sys/stat.h>
#include <sys/time.h>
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
/* The exit code of a command. A signal or a time-out is an error. */
static inline int exit_of(const char *const *args) {
  Command cmd={NULL,args,120,REPORT_MAX,NULL};
  child_drop(&response);
  CHECK(run_process(&cmd,&response));
  return response.code;
}
static inline void execute(const char *const *args, int want) {
  if (exit_of(args)!=want) {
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
/* A job for uses_tmpdir: 1 if the checker accepts one law, else 0. */
static inline int proof_folder(void) {
  const char *text="law def one : Path Flag flagYes flagYes := refl\n";
  return checked_laws((Bytes){(char *)text,strlen(text)},1);
}
/* Run job with TMPDIR set to folder and tell whether it made an entry there.
   An entry changes the modification time, so age the folder first. */
static inline int enters(const char *folder,int (*job)(void),int *code) {
  const struct timeval old[2]={{1,0},{1,0}};
  struct stat st;
  CHECK(!utimes(folder,old) && !setenv("TMPDIR",folder,1));
  *code=job();
  CHECK(!stat(folder,&st));
  return st.st_mtime!=1;
}
/* A job makes its work folder in TMPDIR and removes it at the end. It leaves
   alone a TMPDIR too long for the files inside, and uses /tmp. If a sandbox
   refuses /tmp, the job returns failed. Cover one site for each call, because
   the first site in a job hides the second. The folder is not below temp_root:
   Cargo and Git would find a Cargo.toml and a .git there. */
static inline void uses_tmpdir(const char *name,int (*job)(void),int good,int failed) {
  char made[]="build/tmp dir-XXXXXXXX", probe[]="/tmp/repair-probe.XXXXXXXX", folder[PATH_LIMIT];
  const char *before=getenv("TMPDIR");
  char *saved=before?strdup(before):NULL;
  size_t top, n;
  int code, want;
  CHECK(!before || saved);
  CHECK(mkdtemp(made) && realpath(made,folder));
  top=strlen(folder);
  strcpy(folder+top,"/");
  if (!enters(folder,job,&code)) { fprintf(stderr,"%s ignored TMPDIR\n",name); exit(1); }
  if (code!=good) { fprintf(stderr,"%s in TMPDIR expected %d got %d\n",name,good,code); exit(1); }
  folder[top]=0;
  for (n=top; n<=512; n=strlen(folder)) {
    snprintf(folder+n,sizeof folder-n,"/%0200d",0);
    CHECK(!mkdir(folder,0700));
  }
  want=mkdtemp(probe) && !rmdir(probe) ? good : failed;
  if (enters(folder,job,&code)) {
    fprintf(stderr,"%s used a TMPDIR of %u bytes\n",name,(unsigned)n);
    exit(1);
  }
  if (code!=want) { fprintf(stderr,"%s in /tmp expected %d got %d\n",name,want,code); exit(1); }
  for (; strlen(folder)>top; *strrchr(folder,'/')=0) rmdir(folder);
  if (rmdir(folder)) { fprintf(stderr,"%s left files in %s\n",name,folder); exit(1); }
  CHECK(!(saved?setenv("TMPDIR",saved,1):unsetenv("TMPDIR")));
  free(saved);
}
static inline void finish(const char *label) {
  child_drop(&response);
  printf("%s checks passed (%s)\n",label,temp_root);
}
#endif
