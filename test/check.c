#include "../core/test.h"
#include "cargo.h"
#include <sys/stat.h>

#define GIT "/usr/bin/git","-C",temp_root
#define COMMON "--file","gate/src/lib.rs","--package","batch-gate","--cargo",cargo
#define STAGED "--staged",temp_root,COMMON
#define TARGET "--def","allows","--lib","--test"
#define SINGLE "--at",offset,"--with","<"
static const char *cargo;
static char offset[32];
static char pinned[HASH_CHARS+1];

#define ARTIFACT "{\"reason\":\"compiler-artifact\",\"manifest_path\":\"/tree/gate/Cargo.toml\","\
  "\"profile\":{\"test\":true},\"target\":{\"name\":\"batch_gate\",\"kind\":[\"lib\"],"\
  "\"src_path\":\"/tree/gate/src/lib.rs\"},\"executable\":\"/target/debug/deps/unit\"}\n"
#define FINISHED "{\"reason\":\"build-finished\",\"success\":true}\n"
#define OK "test result: ok. 1 passed; 0 failed; 0 ignored; 0 measured; 4 filtered out; finished in 0.00s\n"
#define PASS "running 1 test\ntest tests::exact ... ok\n" OK

static Outcome observation(const char *s,int exit_code) {
  Session run={0};
  run.o.test="tests::exact";
  run.o.file="gate/src/lib.rs";
  run.o.workspace="";
  Child c={.code=exit_code,.out={strdup(s),strlen(s)}};
  CHECK(c.out.data);
  Reading obs=interpret(&run,&c,"/target","/tree");
  child_drop(&c);
  return obs.kind;
}

static void parsing(void) {
  CHECK(observation(ARTIFACT FINISHED PASS,0)==PASSED);
  CHECK(observation(ARTIFACT FINISHED PASS,101)==NO_RESULT);
  CHECK(observation(ARTIFACT ARTIFACT FINISHED PASS,0)==NO_RESULT);
  CHECK(observation(FINISHED PASS,0)==NO_RESULT);
  CHECK(observation(ARTIFACT FINISHED "running 0 tests\n" OK,0)==NO_TEST);
  CHECK(observation(ARTIFACT FINISHED "running 1 test\ntest tests::prefix ... ok\n" OK,0)==NO_RESULT);
  CHECK(observation(ARTIFACT FINISHED "running 1 test\ntest tests::exact ... ok\n"
                    "test tests::exact ... ok\n" OK,0)==NO_RESULT);
  CHECK(observation(ARTIFACT FINISHED "running 1 test\ntest tests::exact ... FAILED\n" OK,101)==NO_RESULT);
  CHECK(observation(ARTIFACT FINISHED "running 1 test\ntest tests::exact ... FAILED\n",101)==NO_RESULT);
  CHECK(observation(ARTIFACT "{\"reason\":\"build-finished\",\"success\":false}\n" PASS,101)==BUILD_ERROR);
  CHECK(observation(ARTIFACT FINISHED PASS PASS,0)==NO_RESULT);
}

static void directory(const char *name) {
  char path[PATH_LIMIT];
  file_at(path,name);
  CHECK(!mkdir(path,0700));
}
static void copy_file(const char *rel) {
  char path[PATH_LIMIT],from[PATH_LIMIT];
  file_at(path,rel);
  CHECK(join_path(from,"test/workspace",rel));
  Bytes b;
  CHECK(read_bytes(from,SOURCE_MAX,&b));
  CHECK(write_fresh(path,b));
  if (!strcmp(rel,"gate/src/lib.rs")) {
    const char *site=strstr(b.data,"<= cap");
    CHECK(site);
    snprintf(offset,sizeof offset,"%u",(unsigned)(site-b.data));
  }
  drop(&b);
}

static void setup(void) {
  directory("gate");
  directory("gate/src");
  directory("gate/tests");
  const char *init[]={GIT,"init","-q","--template=",NULL};
  execute(init,0);
  copy_file("Cargo.toml");
  copy_file("gate/Cargo.toml");
  copy_file("gate/src/lib.rs");
  copy_file("gate/tests/admission.rs");
  const char *stage[]={GIT,"add","--","Cargo.toml","gate",NULL};
  execute(stage,0);
  const char *plan[]={tool,STAGED,TARGET,"tests::boundaries","--plan",NULL};
  execute(plan,2);
  copy_file("Cargo.lock");
  const char *lock[]={GIT,"add","--","Cargo.lock",NULL};
  execute(lock,0);
  const char *save[]={GIT,"-c","user.name=Fixture","-c","user.email=fixture@example.invalid",
                     "-c","commit.gpgsign=false","commit","-q","-m","Record trusted fixture",NULL};
  execute(save,0);
  char path[PATH_LIMIT];
  file_at(path,"gate/src/lib.rs");
  CHECK(!unlink(path));
  save_text(path,"deliberate worktree difference\n");
}

static void preview(void) {
  const char *untrusted[]={tool,STAGED,TARGET,"tests::boundaries",NULL};
  execute(untrusted,2);
  const char *none[]={tool,STAGED,TARGET,"tests::boundaries","--plan","--at","0",NULL};
  execute(none,2);
  const char *escape[]={tool,STAGED,TARGET,"tests::boundaries","--plan","--workspace","../dir",NULL};
  execute(escape,2);
  const char *bad[]={tool,STAGED,TARGET,"tests::boundaries","--plan","--at",offset,"--with","+",NULL};
  execute(bad,2);
  const char *nested[]={tool,STAGED,"--def","fits","--lib","--test","tests::below","--plan",NULL};
  execute(nested,2);
  const char *plan[]={tool,STAGED,TARGET,"tests::boundaries","--plan",NULL};
  Json *preview=result(plan,0);
  CHECK(jtext(field(preview,"plan"),pinned,sizeof pinned) && valid_hash(pinned));
  Json *j=field(preview,"cargo");
  CHECK(is_number(field(j,"planned"),5) && list_size(field(j,"sites"))==1);
  CHECK(equals(field(field(j,"sites")->first,"from"),"<="));
  CHECK(equals(field(j,"exact"),"tests::boundaries"));
  const char *stale[]={tool,STAGED,TARGET,"tests::below","--trusted","--expect-plan",pinned,NULL};
  execute(stale,2);
  CHECK(!response.out.len && strstr(response.err.data,"plan changed"));
  const char *both[]={tool,STAGED,TARGET,"tests::boundaries","--def","receives","--pair","--plan",NULL};
  j=field(result(both,0),"cargo");
  CHECK(list_size(field(j,"sites"))==2 && is_number(field(j,"planned"),35));
}

static int plan_folder(void) {
  const char *plan[]={tool,STAGED,TARGET,"tests::boundaries","--plan",NULL};
  return exit_of(plan);
}
static void put(const char *name,const char *value) {
  CHECK(!(value?setenv(name,value,1):unsetenv(name)));
}
/* Can the place of this checkout rule out TMPDIR? If not, a job that leaves it
   alone is at fault. The .cargo of the user is no reason. */
static int ruled_out(void) {
  static const char *const names[]={"Cargo.toml","rust-toolchain","rust-toolchain.toml",
                                    ".cargo/config",".cargo/config.toml"};
  const char *own=getenv("CARGO_HOME"),*home=getenv("HOME");
  char dir[PATH_LIMIT],path[PATH_LIMIT],user[PATH_LIMIT]="";
  if (own && *own) snprintf(user,sizeof user,"%s",own);
  else if (home) CHECK(join_path(user,home,".cargo"));
  CHECK(realpath("build",dir));
  if (strchr(dir,':')) return 1;
  for (char *end=dir+strlen(dir);end;end=strrchr(dir,'/')) {
    *end=0;
    for (size_t i=0;i<sizeof names/sizeof *names;i++)
      if (join_path(path,dir,names[i]) && !access(path,F_OK) &&
          (*names[i]!='.' || !join_path(path,dir,".cargo") || strcmp(path,user))) return 1;
  }
  return 0;
}
/* Cargo reads settings in the parents of its folder. The tree holds one such
   file at a time, and job uses TMPDIR only if no file there can change a trial.
   A row without a home keeps HOME and CARGO_HOME of the user. In the others HOME
   is below the tree, and so is CARGO_HOME if it starts with '/'. Without the '/'
   it is a relative path, which Cargo reads from its own folder. The first two
   rows are the control runs of the two kinds: only the place of the checkout can
   rule out TMPDIR there. The result is that of the first one. */
static int settings(int (*job)(void),int good,int failed) {
  static const struct { const char *file,*folder,*home,*cargo_home; int used; } rows[]={
    {"in/plain","in/tmp",NULL,NULL,1}, {"in/plain","in/tmp",".","",1},
    {"in/Cargo.toml","in/tmp",NULL,NULL,0}, {"in/tmp/rust-toolchain","in/tmp",NULL,NULL,0},
    {"rust-toolchain.toml","in/tmp",NULL,NULL,0}, {"in/plain","in/co:lon",NULL,NULL,0},
    {"in/Cargo.toml","link",NULL,NULL,0}, {"in/plain","long",NULL,NULL,0},
    {"rust-toolchain.toml","in/tmp",".","",0}, {".cargo/config","in/tmp","in","",0},
    {".cargo/config.toml","in/tmp","in","",0}, {".cargo/config.toml","in/tmp",".","",1},
    {".cargo/config.toml","in/tmp","in","/.cargo",1}, {".cargo/config.toml","in/tmp",".","/in",0},
    {".cargo/config.toml","in/tmp",".",".cargo",0},
  };
  static const char *const names[]={"TMPDIR","HOME","CARGO_HOME"};
  char made[]="build/parents-XXXXXXXX",probe[]="/tmp/repair-probe.XXXXXXXX",half[300],deep[600];
  char top[PATH_LIMIT],path[PATH_LIMIT],file[PATH_LIMIT],*saved[3];
  const char *const dirs[]={"in",".cargo","in/tmp","in/co:lon",half,deep};
  int code,i,clean[2];
  snprintf(half,sizeof half,"in/%0250d",0);
  snprintf(deep,sizeof deep,"%s/%0250d",half,0);
  for (i=0;i<3;i++) { const char *v=getenv(names[i]); saved[i]=v?strdup(v):NULL; }
  CHECK(mkdtemp(made) && realpath(made,top));
  for (i=0;i<6;i++) CHECK(join_path(path,top,dirs[i]) && !mkdir(path,0700));
  CHECK(join_path(path,top,"link") && !symlink("in/tmp",path));
  CHECK(join_path(path,top,"long") && !symlink(deep,path));
  int unused=mkdtemp(probe) && !rmdir(probe)?good:failed;
  for (size_t r=0;r<sizeof rows/sizeof *rows;r++) {
    const char *own=rows[r].cargo_home;
    int kept=!rows[r].home;
    if (kept) { put("HOME",saved[1]); put("CARGO_HOME",saved[2]); }
    else {
      CHECK(join_path(path,top,rows[r].home));
      put("HOME",path);
      CHECK(join_path(path,*own=='/'?top:made,own));
      put("CARGO_HOME",*own?path:"");
    }
    CHECK(join_path(file,top,rows[r].file) && join_path(path,top,rows[r].folder));
    save_text(file,"");
    int used=enters(path,job,&code);
    if (r<2 && !used) {
      if (!ruled_out()) { fprintf(stderr,"settings row %u ignored TMPDIR\n",(unsigned)r); exit(1); }
      fprintf(stderr,"settings: the place of this checkout rules out TMPDIR, %s\n",
              kept?"so capture is not tested":"so no row with a home shows its use");
    }
    if (r<2) clean[kept]=used;
    if (used!=(rows[r].used && clean[kept]) || code!=(used?good:unused)) {
      fprintf(stderr,"settings row %u (%s): TMPDIR used %d, exit %d\n",(unsigned)r,rows[r].file,used,code);
      exit(1);
    }
    CHECK(!unlink(file));
  }
  CHECK(join_path(path,top,"link") && !unlink(path));
  CHECK(join_path(path,top,"long") && !unlink(path));
  while (i--) CHECK(join_path(path,top,dirs[i]) && !rmdir(path));
  CHECK(!rmdir(top));
  for (i=0;i<3;i++) { put(names[i],saved[i]); free(saved[i]); }
  return clean[1];
}
/* A plan makes the trial folder but starts no Cargo and no checker. */
static void folders(void) {
  uses_tmpdir("checked_laws",proof_folder,1,0);
  if (settings(plan_folder,0,2)) uses_tmpdir("capture",plan_folder,0,2);
}

static void control_failure(const char *name,const char *why) {
  const char *args[]={tool,STAGED,TARGET,name,"--trusted",NULL};
  Json *j=result(args,2);
  CHECK(equals(field(j,"status"),"incomplete") && list_size(field(j,"mutants"))==0);
  CHECK(list_size(field(j,"control"))==2);
  for (Json *r=field(j,"control")->first;r;r=r->next)
    CHECK(equals(field(r,"result"),why));
}

static void trusted(void) {
  char evidence[PATH_LIMIT],report_file[PATH_LIMIT],source[PATH_LIMIT],marker[PATH_LIMIT];
  file_at(evidence,"trial.lang"); file_at(report_file,"survivor.json");
  file_at(source,"gate/src/lib.rs"); file_at(marker,"gate/trial-marker");
  Bytes original;
  CHECK(read_bytes(source,SOURCE_MAX,&original));
  const char *strong[]={tool,STAGED,TARGET,"tests::boundaries","--trusted",
                        "--expect-plan",pinned,"--evidence",evidence,NULL};
  Json *j=result(strong,0);
  CHECK(equals(field(j,"plan"),pinned));
  CHECK(equals(field(j,"schema"),"repair-mutation-v1") && equals(field(j,"status"),"all-killed"));
  CHECK(is_number(field(field(j,"counts"),"killed"),5));
  CHECK(list_size(field(j,"mutants"))==5);
  for (Json *m=field(j,"mutants")->first;m;m=m->next) {
    CHECK(list_size(field(m,"runs"))==2);
    for (Json *r=field(m,"runs")->first;r;r=r->next) {
      CHECK(equals(field(r,"result"),"test-failed") && is_number(field(r,"exit"),101));
      CHECK(equals(field(r,"claim"),"tests::boundaries"));
    }
  }
  const char *proof[]={REPAIR_LANGC,"check","--json",evidence,NULL};
  CHECK(is_number(field(field(result(proof,0),"counts"),"laws_discharged"),5));
  const char *weak[]={tool,"--head",temp_root,COMMON,TARGET,"tests::below","--trusted",SINGLE,
                      "--report",report_file,NULL};
  j=result(weak,1);
  CHECK(equals(field(j,"status"),"survivors") && literal(field(j,"index"),"null"));
  CHECK(is_number(field(field(j,"counts"),"survived"),1) && !access(report_file,F_OK));
  const char *integration[]={tool,STAGED,"--def","allows","--integration","admission",
                             "--test","both_sides","--trusted",SINGLE,NULL};
  CHECK(!setenv("REPAIR_CARGO_TEST_MARKER","1",1));
  j=result(integration,0);
  CHECK(!unsetenv("REPAIR_CARGO_TEST_MARKER"));
  CHECK(equals(field(j,"status"),"all-killed") && access(marker,F_OK));
  control_failure("tests::ignored","test-ignored");
  control_failure("tests::below_prefix","test-filtered");
  const char *arithmetic[]={tool,STAGED,"--def","remaining","--lib","--test","tests::floor",
                            "--trusted",NULL};
  j=result(arithmetic,2);
  CHECK(equals(field(j,"status"),"incomplete"));
  CHECK(is_number(field(field(j,"counts"),"killed"),1));
  CHECK(is_number(field(field(j,"counts"),"unresolved"),1));
  CHECK(equals(field(field(field(j,"mutants")->first->next,"runs")->first,"result"),"build-failed"));
  CHECK(matches(source,digest(original),SOURCE_MAX));
  drop(&original);
  char added[PATH_LIMIT];
  file_at(added,"outside.rs");
  save_text(added,"// An unrelated staged edit also invalidates a plan.\n");
  const char *include[]={GIT,"add","--","outside.rs",NULL};
  execute(include,0);
  execute(strong,2);
  CHECK(!response.out.len && strstr(response.err.data,"plan changed"));
  char link[PATH_LIMIT];
  file_at(link,"link");
  CHECK(!symlink("gate/src/lib.rs",link));
  const char *stage[]={GIT,"add","--","link",NULL};
  execute(stage,0);
  const char *plan[]={tool,STAGED,TARGET,"tests::boundaries","--plan",NULL};
  execute(plan,2);
}
int main(int argc,char **argv) {
  CHECK(argc==3);
  begin(argv[1]);
  cargo=argv[2];
  parsing();
  setup();
  preview();
  folders();
  trusted();
  finish("repair-cargo");
  return 0;
}
