#include "cargo.h"
#include <ctype.h>
#include <stddef.h>
#include <errno.h>
#include <ftw.h>
#include <sys/stat.h>
#include <unistd.h>

#define GIT "/usr/bin/git","--no-replace-objects","-C",s->o.repo

static int git_read(const char *const *argv,const char *input,size_t limit,Bytes *b,int unborn) {
  Command cmd={NULL,argv,45,limit,NULL};
  Child c;
  if (!run_input(&cmd,&c,input?input:"/dev/null")) return 0;
  int ok=!c.code || (unborn && c.code==1 && !c.out.len);
  if (ok) { *b=c.out; c.out=(Bytes){0}; }
  child_drop(&c);
  return ok;
}
static int valid_oid(const char *p,size_t n) {
  if (n!=40 && n!=64) return 0;
  for (size_t i=0;i<n;i++) if (!isxdigit((unsigned char)p[i])) return 0;
  return 1;
}

static int snapshot(Session *s,Snapshot *t) {
  const char *top[]={GIT,"rev-parse","--show-toplevel",NULL};
  const char *head[]={GIT,"rev-parse","--verify","--quiet","HEAD",NULL};
  const char *stage[]={GIT,"ls-files","--stage","-z","--full-name",NULL};
  const char *tree[]={GIT,"ls-tree","-r","-z","--full-tree",t->head,NULL};
  Bytes root={0},ref={0};
  char path[PATH_LIMIT];
  int ok=0;
  if (!git_read(top,NULL,PATH_LIMIT,&root,0) || !root.len ||
      root.data[root.len-1]!='\n' || !realpath(s->o.repo,path)) goto done;
  root.data[root.len-1]=0;
  if (strcmp(root.data,path) || !git_read(head,NULL,128,&ref,!s->o.head)) goto done;
  if (ref.len) {
    if (ref.data[ref.len-1]!='\n' || !valid_oid(ref.data,ref.len-1)) goto done;
    memcpy(t->head,ref.data,ref.len-1);
  }
  if (!git_read(s->o.head?tree:stage,NULL,REPORT_MAX,&t->rows,0) || !t->rows.len) goto done;
  Sha256 hash;
  sha_init(&hash);
  sha_update(&hash,ref.data,ref.len);
  sha_update(&hash,"\0",1);
  sha_update(&hash,t->rows.data,t->rows.len);
  sha_finish(&hash,&t->stamp);
  ok=1;
done:
  drop(&root);
  drop(&ref);
  return ok;
}

int stable(Session *s) {
  Snapshot now={0};
  int ok=snapshot(s,&now) && !strcmp(now.stamp.tag,s->tree.stamp.tag);
  drop(&now.rows);
  return ok;
}

static int inside(char *dst,const Options *o,const char *name) {
  if (*o->workspace) return join_path(dst,o->workspace,name);
  strcpy(dst,name);
  return 1;
}

static int entries(Session *s,Bytes *input) {
  Snapshot *t=&s->tree;
  char lock[PATH_LIMIT],manifest[PATH_LIMIT];
  if (!inside(lock,&s->o,"Cargo.lock") || !inside(manifest,&s->o,"Cargo.toml")) return 0;
  t->entries=calloc(MAX_FILES,sizeof *t->entries);
  input->data=malloc(MAX_FILES*65u);
  if (!t->entries || !input->data) return 0;
  for (size_t i=0;i<t->rows.len;) {
    char *row=t->rows.data+i,*end=memchr(row,0,t->rows.len-i);
    if (!end || t->count==MAX_FILES || end-row<51) return 0;
    char *tab=memchr(row,'\t',(size_t)(end-row));
    if (!tab || tab-row<49) return 0;
    Entry *e=&t->entries[t->count++];
    if (!memcmp(row,"100755 ",7)) e->executable=1;
    else if (memcmp(row,"100644 ",7)) return 0;
    if (s->o.head?memcmp(row+7,"blob ",5)!=0:memcmp(tab-2," 0",2)!=0) return 0;
    const char *oid=row+(s->o.head?12:7);
    size_t len=(size_t)(tab-oid)-(s->o.head?0:2);
    if (!valid_oid(oid,len)) return 0;
    memcpy(e->oid,oid,len);
    memcpy(input->data+input->len,oid,len);
    input->len+=len;
    input->data[input->len++]='\n';
    e->path=tab+1;
    if (!safe_path(e->path) || strlen(e->path)>PATH_LIMIT-200) return 0;
    if (!strcmp(e->path,manifest)) t->manifest=e;
    if (!strcmp(e->path,lock)) t->lock=e;
    if (!strcmp(e->path,s->o.file)) t->selected=e;
    i=(size_t)(end-t->rows.data)+1;
  }
  return t->manifest && t->lock && t->selected;
}

/* Use captured object IDs. Checkout filters, the current files and any
   newly staged changes are outside the source of this trial. */
static int blobs(Session *s) {
  Snapshot *t=&s->tree;
  char *p=t->blobs.data,*limit=p+t->blobs.len;
  for (unsigned i=0;i<t->count;i++) {
    Entry *e=&t->entries[i];
    size_t n=strlen(e->oid);
    if (limit-p<(ptrdiff_t)n+8 || memcmp(p,e->oid,n) || memcmp(p+n," blob ",6)) return 0;
    p+=n+6;
    if (!isdigit((unsigned char)*p)) return 0;
    char *end;
    unsigned long len=strtoul(p,&end,10);
    if (*end!='\n' || len>MAX_TREE || limit-end<(ptrdiff_t)len+2) return 0;
    e->body=(Bytes){end+1,(size_t)len};
    p=e->body.data+len;
    if (*p!='\n') return 0;
    *p++=0;
  }
  if (p!=limit || t->selected->body.len>SOURCE_MAX ||
      memchr(t->selected->body.data,0,t->selected->body.len) ||
      !t->lock->body.len || !t->manifest->body.len) return 0;
  t->source=digest(t->selected->body);
  t->locked=digest(t->lock->body);
  return 1;
}

/* Is .cargo in dir the CARGO_HOME of the user? Cargo reads a relative one from
   its own folder. */
static int users_own(const char *dir) {
  const char *home=getenv("CARGO_HOME"),*leaf="";
  char path[PATH_LIMIT];
  struct stat own,st;
  if (!home || !*home) { home=getenv("HOME"); leaf=".cargo"; }
  return home && *home=='/' && join_path(path,home,leaf) && !stat(path,&own) &&
         join_path(path,dir,".cargo") && !stat(path,&st) &&
         own.st_dev==st.st_dev && own.st_ino==st.st_ino;
}
/* Cargo and rustup read these files in every parent of the folder where Cargo
   runs, so there they can change a trial. Those of the user apply everywhere.
   The directory overrides of rustup are not examined. Cargo also refuses a
   target folder with ':' in its path, and it works below the real path, so the
   limit of private_folder holds for that too. */
static int undisturbed(const char *base) {
  static const char *const names[]={"Cargo.toml","rust-toolchain","rust-toolchain.toml",
                                    ".cargo/config",".cargo/config.toml"};
  char dir[PATH_LIMIT],path[PATH_LIMIT];
  if (!base || !realpath(base,dir) || strlen(dir)>512 || strchr(dir,':')) return 0;
  for (char *end=dir+strlen(dir);end;end=strrchr(dir,'/')) {
    *end=0;
    for (size_t i=0;i<sizeof names/sizeof *names;i++)
      if (join_path(path,dir,names[i]) && !access(path,F_OK) &&
          !(*names[i]=='.' && users_own(dir))) return 0;
  }
  return 1;
}
/* Cargo runs below this folder. */
static int trial_folder(char *dst) {
  if (undisturbed(getenv("TMPDIR"))) return private_folder(dst,"repair-cargo");
  return mkdtemp(strcpy(dst,"/tmp/repair-cargo.XXXXXXXX"))!=NULL;
}

int capture(Session *s) {
  char temp[PATH_LIMIT], ids[PATH_LIMIT];
  const char *args[]={GIT,"cat-file","--batch",NULL};
  Bytes input={0};
  if (!trial_folder(temp)) return 0;
  if (!realpath(temp,s->scratch)) { rmdir(temp); s->scratch[0]=0; return 0; }
  int ok=snapshot(s,&s->tree) && entries(s,&input) && join_path(ids,s->scratch,"objects") &&
         write_fresh(ids,input) && git_read(args,ids,MAX_TREE,&s->tree.blobs,0) &&
         blobs(s) && stable(s);
  drop(&input);
  return ok;
}

int populate(Session *s,const char *root,Bytes source) {
  if (mkdir(root,0700)) return 0;
  for (unsigned i=0;i<s->tree.count;i++) {
    Entry *e=&s->tree.entries[i];
    char path[PATH_LIMIT];
    if (!join_path(path,root,e->path)) return 0;
    for (char *p=path+strlen(root)+1;*p;p++) if (*p=='/') {
      *p=0;
      if (mkdir(path,0700) && errno!=EEXIST) return 0;
      *p='/';
    }
    if (!write_fresh(path,e==s->tree.selected?source:e->body) ||
        (e->executable && chmod(path,0700))) return 0;
  }
  return 1;
}

/* Only called on the runner's own fresh temporary directories. */
static int remove_entry(const char *path,const struct stat *st,int type,struct FTW *info) {
  (void)st;
  (void)info;
  return type==FTW_DP?rmdir(path):unlink(path);
}
int erase_private(const char *root) {
  return nftw(root,remove_entry,16,FTW_DEPTH|FTW_PHYS|FTW_MOUNT)==0;
}

void release_session(Session *s) {
  if (*s->scratch && !erase_private(s->scratch)) diagnostic("private trial directory cleanup failed");
  free(s->tree.entries);
  drop(&s->tree.rows);
  drop(&s->tree.blobs);
}
