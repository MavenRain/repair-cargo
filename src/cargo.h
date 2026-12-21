#ifndef REPAIR_CARGO_H
#define REPAIR_CARGO_H
#include "kit.h"

enum { MAX_FILES=8192, MAX_TRIALS=96, MAX_SITES=32, MAX_NAMES=16,
       MAX_OPS=6, MAX_TREE=32*1024*1024 };
typedef enum { LIBRARY, BINARY, INTEGRATION } Target;
typedef struct {
  const char *repo,*cargo,*file,*package,*test,*target,*workspace,*evidence,*output;
  const char *defs[MAX_NAMES],*replacement[MAX_OPS],*features,*expected;
  unsigned ndefs,points,offsets[MAX_SITES],alternatives,seconds;
  int pair,head,plan,trusted,disable_default;
  Target kind;
} Options;

typedef struct {
  char oid[65];
  const char *path;
  int executable;
  Bytes body;
} Entry;
typedef struct {
  unsigned count;
  Entry *entries,*selected,*lock,*manifest;
  Bytes rows,blobs;
  StoreHash source,stamp,locked;
  char root[PATH_LIMIT],head[65];
} Snapshot;

typedef struct {
  const char *definition,*family,*old,*alternatives[MAX_OPS];
  unsigned offset,line,col,n;
} Site;
typedef struct { Site *site; const char *to; } Edit;
typedef enum {
  PASSED, FAILED, NO_TEST, IGNORED, BUILD_ERROR, NO_RESULT, PROCESS_ERROR, CHANGED, NOT_RUN
} Outcome;
typedef struct {
  Outcome kind;
  int code,built;
} Reading;
typedef struct { Reading value[2]; } Pair;
typedef enum { KILLED, SURVIVED, UNRESOLVED } Verdict;
typedef struct {
  Edit edits[2];
  int n;
  StoreHash digest;
  Pair runs;
  Verdict verdict;
} Trial;
typedef struct {
  Options o;
  Snapshot tree;
  StoreHash plan_hash;
  Site sites[MAX_SITES];
  unsigned nsites,planned,attempted,totals[3];
  Pair control;
  Trial trials[MAX_TRIALS];
  char scratch[PATH_LIMIT];
} Session;

int capture(Session *s);
int stable(Session *s);
void release_session(Session *s);
int populate(Session *s,const char *root,Bytes source);
int erase_private(const char *root);
int schedule(Session *s);
int apply_trial(Session *s,Trial *plan,Bytes *result);
Reading interpret(const Session *s,Child *log,const char *target_dir,const char *checkout);
int run_trials(Session *s);
int report(Session *s);
void plan_json(FILE *out,const Session *s);
int pin_plan(Session *s);
int arguments(const Session *s,const char **args);
#endif
