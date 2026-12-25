#include "kit.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static int64_t now_ms(void) {
  struct timespec t;
  if (clock_gettime(CLOCK_MONOTONIC,&t)) return -1;
  return (int64_t)t.tv_sec*1000 + t.tv_nsec/1000000;
}

static void shut(int *fd) {
  if (*fd >= 0) close(*fd);
  *fd = -1;
}

void child_drop(Child *c) { drop(&c->out); drop(&c->err); }

/* Drain both pipes concurrently. A descendant holding a pipe cannot extend
   the overall deadline. No arguments are passed through a shell. */
int run_process(const Command *s, Child *c) {
  return run_input(s,c,"/dev/null");
}

int run_input(const Command *s, Child *c, const char *input) {
  int fd[2][2] = {{-1,-1},{-1,-1}};
  int status = 0, ok = 0, reaped = 0;
  int64_t start = now_ms();
  pid_t pid = -1;
  struct pollfd watch[2];
  Bytes *streams[2] = {&c->out,&c->err};
  *c = (Child){.code=-1};
  if (start < 0 || !s->cap || s->cap > 32*1024*1024 || !s->seconds) return 0;
  for (int k=0; k<2; ++k) {
    if (pipe(fd[k]) || fcntl(fd[k][0],F_SETFL,O_NONBLOCK) ||
        !(streams[k]->data = malloc(s->cap+1))) goto done;
    watch[k] = (struct pollfd){fd[k][0],POLLIN,0};
  }
  pid = fork();
  if (pid < 0) goto done;
  if (!pid) {
    int nullfd = open(input,O_RDONLY);
    if (setpgid(0,0) || nullfd<0 || dup2(nullfd,0)<0 ||
        dup2(fd[0][1],1)<0 || dup2(fd[1][1],2)<0) _exit(126);
    if (nullfd>2) close(nullfd);
    for (int k=0; k<2; ++k) for (int j=0; j<2; ++j)
      if (fd[k][j]>2) close(fd[k][j]);
    if (s->dir && chdir(s->dir)) _exit(126);
    if (s->target_dir) {
      if (setenv("CARGO_TARGET_DIR",s->target_dir,1) ||
          setenv("CARGO_BUILD_BUILD_DIR",s->target_dir,1) ||
          setenv("CARGO_NET_OFFLINE","true",1) || setenv("CARGO_INCREMENTAL","0",1) ||
          setenv("RUSTC_WRAPPER","",1) || setenv("RUSTC_WORKSPACE_WRAPPER","",1) ||
          setenv("PWD",s->dir,1) || unsetenv("OLDPWD") || unsetenv("GIT_DIR") ||
          unsetenv("GIT_WORK_TREE") || unsetenv("GIT_INDEX_FILE")) _exit(126);
    }
    execv(s->argv[0],(char *const *)s->argv);
    _exit(127);
  }
  (void)setpgid(pid,pid);
  shut(&fd[0][1]); shut(&fd[1][1]);
  for (;;) {
    int64_t now = now_ms();
    if (now<0 || now-start >= (int64_t)s->seconds*1000) goto done;
    if (watch[0].fd<0 && watch[1].fd<0) {
      pid_t n = waitpid(pid,&status,WNOHANG);
      if (n==pid) { reaped=1; break; }
      if (n<0 && errno!=EINTR) goto done;
      struct timespec delay={0,2000000};
      nanosleep(&delay,NULL);
      continue;
    }
    if (poll(watch,2,50)<0) {
      if (errno==EINTR) continue;
      goto done;
    }
    for (int k=0; k<2; ++k) if (watch[k].revents) {
      Bytes *b=streams[k];
      ssize_t n=read(watch[k].fd,b->data+b->len,s->cap+1-b->len);
      if (n<0 && (errno==EINTR || errno==EAGAIN)) continue;
      if (n<0 || (size_t)n>s->cap-b->len) goto done;
      if (!n) { watch[k].fd=-1; shut(&fd[k][0]); }
      b->len+=(size_t)n;
      b->data[b->len]=0;
    }
  }
  if (WIFEXITED(status)) {
    c->code = WEXITSTATUS(status);
    ok = 1;
  }
done:
  if (pid>0 && !reaped) {
    kill(-pid,SIGKILL); kill(pid,SIGKILL);
    while (waitpid(pid,NULL,0)<0 && errno==EINTR) {}
  }
  for (int k=0;k<2;++k) { shut(&fd[k][0]); shut(&fd[k][1]); }
  if (!ok) child_drop(c);
  return ok;
}

int checked_laws(Bytes src, unsigned min_laws) {
  char dir[PATH_LIMIT];
  char file[PATH_LIMIT];
  const char *argv[]={REPAIR_LANGC,"check","--json",file,NULL};
  Command cmd={NULL,argv,30,65536,NULL};
  JsonFrame *frame=NULL;
  Child c={0};
  unsigned laws,typed,parsed;
  int ok=0;
  if (!private_folder(dir,"repair-proof")) return 0;
  if (!join_path(file,dir,"policy.lang") || !write_fresh(file,src)) goto end;
  if (run_process(&cmd,&c) && c.code==0 && (frame=malloc(sizeof *frame))) {
    Json *j=mcp_parse(frame,c.out.data,c.out.len), *counts=field(j,"counts");
    ok=equals(field(j,"schema"),"repair-check-v1") && literal(field(j,"ok"),"true") &&
       list_size(field(j,"diagnostics"))==0 && juint(field(counts,"parsed"),&parsed) &&
       juint(field(counts,"typed"),&typed) && typed==parsed &&
       juint(field(counts,"laws_discharged"),&laws) && laws>=min_laws && laws<=typed;
  }
  if (!ok && c.err.len) fprintf(stderr,"repair checker: %.500s\n",c.err.data);
  unlink(file);
end:
  free(frame);
  child_drop(&c);
  rmdir(dir);
  return ok;
}
