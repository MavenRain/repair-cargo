#include "cargo.h"
#include <ctype.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

int arguments(const Session *s,const char **a) {
  const Options *o=&s->o;
  int i=0;
  a[i++]=o->cargo; a[i++]="test"; a[i++]="--offline"; a[i++]="--frozen";
  a[i++]="--manifest-path"; a[i++]="Cargo.toml";
  a[i++]="--package"; a[i++]=o->package;
  if (o->kind==LIBRARY) a[i++]="--lib";
  else {
    a[i++]=o->kind==BINARY?"--bin":"--test";
    a[i++]=o->target;
  }
  if (o->disable_default) a[i++]="--no-default-features";
  if (o->features) { a[i++]="--features"; a[i++]=o->features; }
  a[i++]="--message-format=json"; a[i++]="--";
  a[i++]="--exact"; a[i++]=o->test; a[i++]="--test-threads=1";
  a[i++]="--color"; a[i++]="never"; a[i++]="--format"; a[i++]="pretty";
  a[i]=NULL;
  return i;
}

static int child_of(const char *dir,const char *path) {
  return !strncmp(dir,path,strlen(dir)) && path[strlen(dir)]=='/' && safe_path(path+strlen(dir)+1);
}

/* For an out-of-line module the crate root alone cannot tell us whether
   rustc saw this file. Look for its dependency rule in the private build. */
static int module_input(const Session *s,const char *exe,const char *path) {
  char dir[PATH_LIMIT],file[PATH_LIMIT];
  strcpy(dir,exe);
  char *slash=strrchr(dir,'/');
  if (!slash) return 0;
  *slash=0;
  DIR *d=opendir(dir);
  if (!d) return 0;
  struct dirent *item;
  int seen=0;
  const char *rel=s->o.file;
  if (*s->o.workspace) rel+=strlen(s->o.workspace)+1;
  while (!seen && (item=readdir(d))) {
    size_t len=strlen(item->d_name);
    if (len<3 || strcmp(item->d_name+len-2,".d") || !join_path(file,dir,item->d_name)) continue;
    Bytes b={0};
    if (!read_bytes(file,REPORT_MAX,&b)) continue;
    char *rest=NULL;
    for (char *row=strtok_r(b.data,"\n",&rest);row;row=strtok_r(NULL,"\n",&rest)) {
      size_t n=strlen(row);
      if (!n || row[n-1]!=':') continue;
      row[n-1]=0;
      if (!strcmp(row,rel) || !strcmp(row,path)) { seen=1; break; }
    }
    drop(&b);
  }
  closedir(d);
  return seen;
}

static int summary(const char *line,int pass) {
  const char *prefix=pass?
    "test result: ok. 1 passed; 0 failed; 0 ignored; 0 measured; ":
    "test result: FAILED. 0 passed; 1 failed; 0 ignored; 0 measured; ";
  if (strncmp(line,prefix,strlen(prefix))) return 0;
  line+=strlen(prefix);
  if (!isdigit((unsigned char)*line)) return 0;
  while (isdigit((unsigned char)*line)) ++line;
  return !strncmp(line," filtered out;",14);
}

static Outcome harness(const char *test,char *lines,int code) {
  char prefix[520];
  snprintf(prefix,sizeof prefix,"test %s ... ",test);
  int running=0,finished=0,read=0,passed=0;
  char *save=NULL;
  for (char *p=strtok_r(lines,"\n",&save);p;p=strtok_r(NULL,"\n",&save)) {
    if (!strcmp(p,"running 0 tests") && !running) return NO_TEST;
    if (!strncmp(p,"running ",8)) {
      if (running++ || strcmp(p,"running 1 test")) return NO_RESULT;
    } else if (!strncmp(p,prefix,strlen(prefix))) {
      if (!running || read++) return NO_RESULT;
      const char *word=p+strlen(prefix);
      if (!strncmp(word,"ignored",7)) return IGNORED;
      if (!strcmp(word,"ok")) passed=1;
      else if (strcmp(word,"FAILED")) return NO_RESULT;
    } else if (!strncmp(p,"test result:",12)) {
      if (!read || finished++ || !summary(p,passed)) return NO_RESULT;
    } else if (!read || finished || !strncmp(p,"test ",5) || !strncmp(p,"{\"reason\":",10)) {
      return NO_RESULT;
    }
  }
  if (!finished || code!=(passed?0:101)) return NO_RESULT;
  return passed?PASSED:FAILED;
}

Reading interpret(const Session *s,Child *log,const char *target_dir,const char *checkout) {
  char chosen[PATH_LIMIT],path[PATH_LIMIT],exe[PATH_LIMIT]={0},manifest[PATH_LIMIT];
  Reading r={NO_RESULT,log->code,0};
  if (!join_path(chosen,checkout,s->o.file) || memchr(log->out.data,0,log->out.len)) return r;
  int artifacts=0,source=0;
  JsonFrame frame;
  char *line=log->out.data;
  while (*line) {
    char *end=strchr(line,'\n');
    if (!end) return r;
    *end=0;
    Json *j=mcp_parse(&frame,line,(size_t)(end-line));
    const Json *why=field(j,"reason");
    line=end+1;
    if (!why) return r;
    if (equals(why,"build-finished")) {
      if (!literal(field(j,"success"),"true")) { r.kind=BUILD_ERROR; return r; }
      r.built=1;
      if (artifacts!=1 || (!source && !module_input(s,exe,chosen))) return r;
      r.kind=harness(s->o.test,line,log->code);
      return r;
    }
    if (!equals(why,"compiler-artifact")) continue;
    Json *target=field(j,"target"),*kinds=field(target,"kind");
    if (equals(field(target,"src_path"),chosen)) source=1;
    if (!literal(field(field(j,"profile"),"test"),"true") ||
        literal(field(j,"executable"),"null")) continue;
    static const char *kind[]={"lib","bin","test"};
    if (++artifacts!=1 || list_size(kinds)!=1 || !equals(kinds->first,kind[s->o.kind]) ||
        (s->o.kind!=LIBRARY && !equals(field(target,"name"),s->o.target)) ||
        !jtext(field(j,"manifest_path"),manifest,sizeof manifest) || !child_of(checkout,manifest) ||
        !jtext(field(target,"src_path"),path,sizeof path) || !child_of(checkout,path) ||
        !jtext(field(j,"executable"),exe,sizeof exe) || !child_of(target_dir,exe)) return r;
  }
  if (log->code) r.kind=BUILD_ERROR;
  return r;
}

/* Preserve the compiler's environment for libtest. Each invocation starts
   from the same captured bytes and has its own target and working tree. */
static int once(Session *s,Bytes selected,Reading *result) {
  char dir[PATH_LIMIT],checkout[PATH_LIMIT],target[PATH_LIMIT],cwd[PATH_LIMIT],path[PATH_LIMIT];
  if (!join_path(dir,s->scratch,"attempt-XXXXXXXX") || !mkdtemp(dir) ||
      !join_path(checkout,dir,"source") || !join_path(target,dir,"target") ||
      !populate(s,checkout,selected) || mkdir(target,0700)) return 0;
  if (*s->o.workspace) {
    if (!join_path(cwd,checkout,s->o.workspace)) return 0;
  } else strcpy(cwd,checkout);
  const char *args[32];
  arguments(s,args);
  Command cmd={cwd,args,s->o.seconds,REPORT_MAX,target};
  Child c={0};
  *result=(Reading){PROCESS_ERROR,-1,0};
  if (run_process(&cmd,&c)) {
    *result=interpret(s,&c,target,checkout);
    for (unsigned i=0;i<s->tree.count;i++) {
      Entry *e=&s->tree.entries[i];
      Bytes want=e==s->tree.selected?selected:e->body;
      if (!join_path(path,checkout,e->path) || !matches(path,digest(want),MAX_TREE)) {
        result->kind=CHANGED;
        break;
      }
    }
  }
  child_drop(&c);
  return erase_private(dir);
}

static int twice(Session *s,Bytes source,Pair *p) {
  return once(s,source,&p->value[0]) && once(s,source,&p->value[1]);
}

int run_trials(Session *s) {
  if (!twice(s,s->tree.selected->body,&s->control)) return 0;
  if (s->control.value[0].kind!=PASSED || s->control.value[1].kind!=PASSED) return 1;
  for (unsigned i=0;i<s->planned;i++) {
    Trial *t=&s->trials[i];
    Bytes changed={0};
    int ok=apply_trial(s,t,&changed) && twice(s,changed,&t->runs);
    drop(&changed);
    if (!ok) return 0;
    Outcome a=t->runs.value[0].kind,b=t->runs.value[1].kind;
    t->verdict=a!=b?UNRESOLVED:a==PASSED?SURVIVED:a==FAILED?KILLED:UNRESOLVED;
    s->totals[t->verdict]++;
    s->attempted++;
  }
  return 1;
}
