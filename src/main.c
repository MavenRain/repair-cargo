#include "cargo.h"
#include <ctype.h>
#include <unistd.h>

static const char help[]=
  "Usage: repair-cargo (--plan | --trusted) (--staged REPO | --head REPO)\n"
  "  --package NAME (--lib | --bin NAME | --integration NAME) --test EXACT\n"
  "  --file RELATIVE.rs --def NAME ... [--workspace DIR] [--cargo ABSOLUTE]\n"
  "  [--at BYTE ...] [--with TOKEN ...] [--pair] [--timeout SECONDS]\n"
  "  [--features A,B] [--no-default-features] [--expect-plan SHA256]\n"
  "  [--evidence NEW.lang] [--report NEW.json]\n"
  "Use --plan to inspect candidates without invoking Cargo. --trusted executes local code.\n"
  "Exit 0 for all killed, 1 for survivors, 2 for unresolved or invalid input.\n";

static int label(const char *s,int features) {
  if (!s || !*s || strlen(s)>255 || *s=='-') return 0;
  for (;*s;s++) if (!isalnum((unsigned char)*s) && *s!='_' && *s!='-' &&
      !(features && (*s==',' || *s=='/'))) return 0;
  return 1;
}
static int test_name(const char *s) {
  if (!s || !*s || strlen(s)>400) return 0;
  while (*s) {
    if (!isalpha((unsigned char)*s) && *s!='_') return 0;
    while (isalnum((unsigned char)*s) || *s=='_') ++s;
    if (!*s) return 1;
    if (s[0]!=':' || s[1]!=':') return 0;
    s+=2;
  }
  return 0;
}
static int append(const char **list,unsigned *n,unsigned max,const char *v) {
  if (*n>=max) return 0;
  for (unsigned i=0;i<*n;i++) if (!strcmp(list[i],v)) return 0;
  list[(*n)++]=v;
  return 1;
}
static int parse(Options *o,int argc,char **argv) {
  for (int i=1;i<argc;i++) {
    const char *k=argv[i];
    if (!strcmp(k,"--trusted") && !o->trusted) { o->trusted=1; continue; }
    if (!strcmp(k,"--plan") && !o->plan) { o->plan=1; continue; }
    if (!strcmp(k,"--pair") && !o->pair) { o->pair=1; continue; }
    if (!strcmp(k,"--no-default-features") && !o->disable_default) {
      o->disable_default=1;
      continue;
    }
    if (!strcmp(k,"--lib") && !o->target) { o->target="lib"; o->kind=LIBRARY; continue; }
    if (++i==argc || !*argv[i]) return 0;
    const char *v=argv[i];
    if (!strcmp(k,"--staged") && !o->repo) o->repo=v;
    else if (!strcmp(k,"--head") && !o->repo) { o->repo=v; o->head=1; }
    else if (!strcmp(k,"--workspace") && !o->workspace && safe_path(v)) o->workspace=v;
    else if (!strcmp(k,"--file") && !o->file && safe_path(v)) o->file=v;
    else if (!strcmp(k,"--package") && !o->package && label(v,0)) o->package=v;
    else if (!strcmp(k,"--bin") && !o->target && label(v,0)) { o->target=v; o->kind=BINARY; }
    else if (!strcmp(k,"--integration") && !o->target && label(v,0)) { o->target=v; o->kind=INTEGRATION; }
    else if (!strcmp(k,"--features") && !o->features && label(v,1)) o->features=v;
    else if (!strcmp(k,"--test") && !o->test && test_name(v)) o->test=v;
    else if (!strcmp(k,"--cargo") && !o->cargo && *v=='/') o->cargo=v;
    else if (!strcmp(k,"--evidence") && !o->evidence) o->evidence=v;
    else if (!strcmp(k,"--report") && !o->output) o->output=v;
    else if (!strcmp(k,"--expect-plan") && !o->expected && valid_hash(v)) o->expected=v;
    else if (!strcmp(k,"--timeout") && !o->seconds) {
      if (!decimal(v,&o->seconds) || !o->seconds || o->seconds>1800) return 0;
    } else if (!strcmp(k,"--def") && name_ok(v) && strlen(v)<=96) {
      if (!append(o->defs,&o->ndefs,MAX_NAMES,v)) return 0;
    } else if (!strcmp(k,"--at") && o->points<MAX_SITES) {
      unsigned n;
      if (!decimal(v,&n)) return 0;
      for (unsigned j=0;j<o->points;j++) if (o->offsets[j]==n) return 0;
      o->offsets[o->points++]=n;
    } else if (!strcmp(k,"--with")) {
      if (!append(o->replacement,&o->alternatives,MAX_OPS,v)) return 0;
    } else return 0;
  }
  if (!o->cargo) o->cargo=CARGO_BIN;
  if (!o->workspace) o->workspace="";
  if (!o->seconds) o->seconds=120;
  if (o->plan==o->trusted || !o->repo || !o->file || !o->package || !o->target ||
      !o->test || !o->ndefs || (o->plan && (o->evidence || o->output)) ||
      (o->alternatives && (o->points!=1 || o->pair)) ||
      strlen(o->file)<4 || strcmp(o->file+strlen(o->file)-3,".rs")) return 0;
  if (*o->workspace && (strncmp(o->file,o->workspace,strlen(o->workspace)) ||
                        o->file[strlen(o->workspace)]!='/')) return 0;
  return 1;
}

int main(int argc,char **argv) {
  if (argc==2 && !strcmp(argv[1],"--help")) { fputs(help,stdout); return 0; }
  Session *s=calloc(1,sizeof *s);
  if (!s) return 2;
  int code=2;
  if (!parse(&s->o,argc,argv)) fputs(help,stderr);
  else if (!capture(s))
    diagnostic("cannot freeze the Git root, tracked manifest, Cargo.lock and source as regular files");
  else if (!schedule(s))
    diagnostic("no unambiguous mutation plan, check definitions, sites, alternatives and size limits");
  else if (!pin_plan(s)) diagnostic("mutation plan changed, preview it again before running");
  else if (s->o.plan) {
    printf("{\"schema\":\"repair-cargo-plan-v1\",\"plan\":\"%s\",\"cargo\":",s->plan_hash.tag);
    plan_json(stdout,s);
    puts("}");
    code=0;
  } else if (access(s->o.cargo,X_OK)) diagnostic("Cargo binary unavailable");
  else if (!run_trials(s) || !stable(s)) diagnostic("source changed or disposable checkout failed");
  else code=report(s);
  release_session(s);
  free(s);
  return code;
}
