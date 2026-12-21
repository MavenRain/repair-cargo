#include "cargo.h"
#include <ctype.h>

typedef struct { const char *p; unsigned n,line,col; int mate; } Token;
static int is(Token t,const char *s) {
  return strlen(s)==t.n && !memcmp(t.p,s,t.n);
}
static int word(char c) { return isalnum((unsigned char)c) || c=='_' || (unsigned char)c>=128; }

/* Keep comments and string contents out of the token stream. Lex Rust
   lifetimes separately from quoted characters. */
static const char *opaque(const char *p,int *error) {
  const char *q=p;
  if (!strncmp(p,"//",2)) return p+strcspn(p,"\n");
  if (!strncmp(p,"/*",2)) {
    unsigned depth=1;
    for (q=p+2;*q;) {
      if (!strncmp(q,"/*",2)) { depth++; q+=2; }
      else if (!strncmp(q,"*/",2)) { q+=2; if (!--depth) return q; }
      else ++q;
    }
    *error=1;
    return p;
  }
  if (*q=='b' || *q=='c') q++;
  if (*q=='r') {
    const char *start=++q;
    while (*q=='#') q++;
    if (*q!='"') return p;
    size_t marks=(size_t)(q-start);
    for (++q;*q;q++) if (*q=='"' && !strncmp(q+1,start,marks)) return q+1+marks;
    *error=1;
    return p;
  }
  if (*q!='"' && *q!='\'') return p;
  char quote=*q++;
  if (quote=='\'' && word(*q)) {
    const char *start=q;
    while (word(*q)) q++;
    if (*q!='\'') return start==p+1?q:p;
    return q+1;
  }
  while (*q) {
    if (*q==quote) return q+1;
    if (*q=='\\' && q[1]) ++q;
    ++q;
  }
  *error=1;
  return p;
}

static int tokenize(Bytes source,Token *tokens,int *used) {
  static const char *const ops[]={"<<=",">>=","..=","<=",">=","==","!=","&&","||","->","=>",
    "<<",">>","::","..","+=","-=","*=","/=","&=","|=",NULL};
  int stack[256],depth=0;
  unsigned col=1,line=1;
  const char *p=source.data;
  while (*p) {
    int error=0;
    const char *q=opaque(p,&error);
    if (error) return 0;
    if (q==p && isspace((unsigned char)*p)) q++;
    if (p==q) {
      int i=(*used)++;
      if (word(*p)) while (word(*q)) q++;
      else {
        q++;
        for (int j=0;ops[j];j++) {
          size_t n=strlen(ops[j]);
          if (!strncmp(p,ops[j],n)) { q=p+n; break; }
        }
      }
      tokens[i]=(Token){p,(unsigned)(q-p),line,col,-1};
      if (strchr("([{",*p)) {
        if (depth==256) return 0;
        stack[depth++]=i;
      }
      if (strchr(")]}",*p)) {
        if (!depth) return 0;
        int j=stack[--depth];
        char open=*tokens[j].p;
        if ((open=='(' && *p!=')') || (open=='[' && *p!=']') || (open=='{' && *p!='}')) return 0;
        tokens[i].mate=j;
        tokens[j].mate=i;
      }
    }
    for (;p<q;p++) {
      if (*p=='\n') { ++line; col=1; }
      else ++col;
    }
  }
  return !depth;
}

typedef struct { const char *name,*ops[MAX_OPS+1]; } Group;
static const Group families[]={
  {"comparison",{"<","<=",">",">=","==","!=",NULL}},
  {"boolean",{"&&","||",NULL}},
  {"boolean",{"true","false",NULL}},
  {"arithmetic",{"+","-",NULL}},
  {"arithmetic",{"saturating_sub","wrapping_sub","checked_sub",NULL}},
  {"arithmetic",{"saturating_add","wrapping_add","checked_add",NULL}},
  {"boundary",{"0","1",NULL}}
};
static int choose(Session *s,Token *t,int i,const char *name) {
  Options *o=&s->o;
  unsigned at=(unsigned)(t[i].p-s->tree.selected->body.data);
  if (o->points) {
    unsigned k=0;
    while (k<o->points && o->offsets[k]!=at) ++k;
    if (k==o->points) return 1;
  }
  if (is(t[i-1],".") && (is(t[i],"0") || is(t[i],"1"))) return 1;
  for (unsigned j=0;j<sizeof families/sizeof *families;j++) {
    const Group *g=&families[j];
    int k=0;
    while (g->ops[k] && !is(t[i],g->ops[k])) ++k;
    if (!g->ops[k]) continue;
    if (s->nsites==MAX_SITES) return 0;
    Site *site=&s->sites[s->nsites++];
    site->offset=at;
    site->line=t[i].line;
    site->col=t[i].col;
    site->definition=name;
    site->family=g->name;
    site->old=g->ops[k];
    for (int a=0;g->ops[a];a++) {
      if (a==k) continue;
      if (o->alternatives) {
        unsigned z=0;
        while (z<o->alternatives && strcmp(o->replacement[z],g->ops[a])) ++z;
        if (z==o->alternatives) continue;
      }
      site->alternatives[site->n++]=g->ops[a];
    }
    return site->n && (!o->alternatives || o->alternatives==site->n);
  }
  return 1;
}

/* Free functions with an unambiguous top-level body. Skip all nested
   containers at file level, including macro token trees and test modules. */
static int resolve(Session *s,Token *t,int used) {
  Options *o=&s->o;
  int found[MAX_NAMES]={0},attribute=0;
  for (int i=0;i<used;i++) {
    if (is(t[i],"#")) { attribute=1; continue; }
    if (is(t[i],";") || is(t[i],"{")) attribute=0;
    if (t[i].mate>i) { i=t[i].mate; continue; }
    if (!is(t[i],"fn") || i+2>=used || !is(t[i+2],"(")) continue;
    unsigned j=0;
    while (j<o->ndefs && !is(t[i+1],o->defs[j])) ++j;
    if (j==o->ndefs) continue;
    if (attribute || found[j]++) return 0;
    int start=t[i+2].mate+1;
    while (start<used && !is(t[start],"{") && !is(t[start],";")) {
      if (t[start].mate>start) start=t[start].mate;
      ++start;
    }
    if (start>=used || !is(t[start],"{")) return 0;
    int end=t[start].mate;
    unsigned n=s->nsites;
    for (int k=start+1;k<end;k++) {
      if (is(t[k],"fn") || is(t[k],"#") || is(t[k],"mod")) return 0;
      if (is(t[k],"!") && t[k+1].mate>k && word(*t[k-1].p)) {
        k=t[k+1].mate;
        continue;
      }
      if (!choose(s,t,k,o->defs[j])) return 0;
    }
    if (s->nsites==n) return 0;
    i=end;
    attribute=0;
  }
  for (unsigned i=0;i<o->ndefs;i++) if (found[i]!=1) return 0;
  return (!o->points || s->nsites==o->points) && (!o->pair || s->nsites==2);
}
static int add(Session *s,Edit a,Edit b) {
  if (s->planned==MAX_TRIALS) return 0;
  Trial *p=&s->trials[s->planned++];
  p->n=b.site?2:1;
  p->edits[0]=a;
  p->edits[1]=b;
  return 1;
}
int schedule(Session *s) {
  Bytes b=s->tree.selected->body;
  Token *t=calloc(b.len+1,sizeof *t);
  int n=0,ok=t && tokenize(b,t,&n) && resolve(s,t,n);
  free(t);
  if (!ok) return 0;
  for (unsigned i=0;i<s->nsites;i++) {
    Site *a=&s->sites[i];
    for (unsigned j=0;j<a->n;j++)
      if (!add(s,(Edit){a,a->alternatives[j]},(Edit){0})) return 0;
  }
  if (s->o.pair) {
    Site *a=s->sites,*b=a+1;
    for (unsigned j=0;j<a->n;j++) for (unsigned k=0;k<b->n;k++)
      if (!add(s,(Edit){a,a->alternatives[j]},(Edit){b,b->alternatives[k]})) return 0;
  }
  return s->planned>0;
}

int apply_trial(Session *s,Trial *p,Bytes *dest) {
  Bytes src=s->tree.selected->body;
  char *data=malloc(src.len+128);
  if (!data) return 0;
  size_t copied=0,at=0;
  for (int i=0;i<p->n;i++) {
    Edit e=p->edits[i];
    size_t n=e.site->offset-copied;
    memcpy(data+at,src.data+copied,n);
    at+=n;
    copied=e.site->offset+strlen(e.site->old);
    memcpy(data+at,e.to,strlen(e.to));
    at+=strlen(e.to);
  }
  memcpy(data+at,src.data+copied,src.len-copied+1);
  *dest=(Bytes){data,at+src.len-copied};
  p->digest=digest(*dest);
  return strcmp(p->digest.tag,s->tree.source.tag)!=0;
}
