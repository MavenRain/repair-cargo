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
  trusted();
  finish("repair-cargo");
  return 0;
}
