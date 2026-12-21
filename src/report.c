#include "cargo.h"
#include "policy.inc"

static const char *outcomes[]={
  "test-passed","test-failed","test-filtered","test-ignored","build-failed",
  "unverified-output","process-failed","tracked-input-changed","not-run"
};
static const char *verdicts[]={"killed","survived","unresolved"};
static const char *decisions[]={"killedMutant","survivor","unresolvedTrial"};

void plan_json(FILE *out,const Session *s) {
  const Options *o=&s->o;
  const Snapshot *t=&s->tree;
  const char *args[32];
  int n=arguments(s,args);
  fputs("{\"package\":",out); quoted(out,o->package);
  fprintf(out,",\"targetKind\":\"%s\",\"target\":",
          o->kind==LIBRARY?"lib":o->kind==BINARY?"bin":"test");
  quoted(out,o->target);
  fputs(",\"exact\":",out); quoted(out,o->test);
  fputs(",\"file\":",out); quoted(out,o->file);
  fputs(",\"workspace\":",out); quoted(out,*o->workspace?o->workspace:".");
  fprintf(out,",\"mode\":\"%s\",\"snapshot\":\"%s\",\"source\":\"%s\","
    "\"lock\":\"%s\",\"files\":%u,\"planned\":%u,\"timeout\":%u,\"head\":",
    o->head?"head":"staged",t->stamp.tag,t->source.tag,t->locked.tag,t->count,s->planned,o->seconds);
  if (*t->head) quoted(out,t->head); else fputs("null",out);
  fputs(",\"argv\":[",out);
  for (int i=0;i<n;i++) { if (i) fputc(',',out); quoted(out,args[i]); }
  fputs("],\"sites\":[",out);
  for (unsigned i=0;i<s->nsites;i++) {
    const Site *site=&s->sites[i];
    if (i) fputc(',',out);
    fprintf(out,"{\"definition\":\"%s\",\"site\":%u,\"line\":%u,\"column\":%u,"
      "\"family\":\"%s\",\"from\":\"%s\",\"alternatives\":[",
      site->definition,site->offset,site->line,site->col,site->family,site->old);
    for (unsigned j=0;j<site->n;j++) {
      if (j) fputc(',',out);
      quoted(out,site->alternatives[j]);
    }
    fputs("]}",out);
  }
  fputs("]}",out);
}

static void observation(FILE *out,Reading r) {
  int exact=r.kind==PASSED || r.kind==FAILED;
  fprintf(out,"(observedTest (pair %s (pair %s %s)))",
          r.built?"flagYes":"flagNo",exact?"flagYes":"flagNo",
          r.kind==PASSED?"acceptedCheck":r.kind==FAILED?"counterexample":"inconclusive");
}
static void repeat(FILE *out,const Pair *p) {
  fputs("(pair ",out); observation(out,p->value[0]); fputc(' ',out);
  observation(out,p->value[1]); fputc(')',out);
}
static int close_ok(FILE *f) {
  int ok=!ferror(f);
  return !fclose(f) && ok;
}

int pin_plan(Session *s) {
  Bytes b={0};
  FILE *out=open_memstream(&b.data,&b.len);
  if (!out) return 0;
  plan_json(out,s);
  int ok=close_ok(out);
  if (ok) s->plan_hash=digest(b);
  drop(&b);
  return ok && (!s->o.expected || !strcmp(s->plan_hash.tag,s->o.expected));
}

static int proof(Session *s,Bytes *b) {
  FILE *f=open_memstream(&b->data,&b->len);
  if (!f) return 0;
  fwrite(domain_source,1,domain_source_len,f);
  fputs("\n-- ",f); plan_json(f,s);
  fputs("\ndef baselineRuns : Repetition := ",f);
  repeat(f,&s->control);
  Outcome a=s->control.value[0].kind,c=s->control.value[1].kind;
  fprintf(f,"\nlaw def baselineEvidence : Path Observation (repeatResult baselineRuns) %s := refl\n",
          a!=c?"inconclusive":a==PASSED?"acceptedCheck":a==FAILED?"counterexample":"inconclusive");
  for (unsigned i=0;i<s->attempted;i++) {
    const Trial *t=&s->trials[i];
    fprintf(f,"-- %s\ndef attempt%u : Trial := pair baselineRuns ",t->digest.tag,i);
    repeat(f,&t->runs);
    fputc('\n',f);
  }
  fputs("def observedTrials : List Trial :=\n  ",f);
  for (unsigned i=0;i<s->attempted;i++) fprintf(f,"(cons attempt%u ",i);
  fputs("nil",f);
  for (unsigned i=0;i<s->attempted;i++) fputc(')',f);
  fputs("\nlaw def trialResults : Path (Prod (List MutationVerdict) TrialTotals)\n"
        "  (pair (map mutationVerdict observedTrials) (countTrials observedTrials))\n  (pair ",f);
  for (unsigned i=0;i<s->attempted;i++) fprintf(f,"(cons %s ",decisions[s->trials[i].verdict]);
  fputs("nil",f);
  for (unsigned i=0;i<s->attempted;i++) fputc(')',f);
  fprintf(f," (pair %u (pair %u %u))) := refl\n",s->totals[KILLED],s->totals[SURVIVED],s->totals[UNRESOLVED]);
  return close_ok(f) && b->len<=SOURCE_MAX && checked_laws(*b,5);
}

static void readings(FILE *out,const Session *s,const Pair *p) {
  fputc('[',out);
  for (unsigned i=0;i<2;i++) {
    Reading r=p->value[i];
    if (i) fputc(',',out);
    fprintf(out,"{\"result\":\"%s\",\"exit\":%d,\"claim\":",outcomes[r.kind],r.code);
    if (r.kind==PASSED || r.kind==FAILED) quoted(out,s->o.test);
    else fputs("null",out);
    fprintf(out,",\"built\":%s}",r.built?"true":"false");
  }
  fputc(']',out);
}

static int encode(Session *s,Bytes *b,StoreHash cert,int code) {
  FILE *out=open_memstream(&b->data,&b->len);
  if (!out) return 0;
  fputs("{\"schema\":\"repair-mutation-v1\",\"language\":\"rust\",\"file\":",out);
  quoted(out,s->o.file);
  fprintf(out,",\"rule\":\"general\",\"source\":\"%s\",\"index\":",s->tree.source.tag);
  if (s->o.head) fputs("null",out); else quoted(out,s->tree.stamp.tag);
  fprintf(out,",\"evidence\":\"%s\",\"control\":",cert.tag);
  readings(out,s,&s->control);
  fputs(",\"claims\":[",out); quoted(out,s->o.test);
  fprintf(out,"],\"status\":\"%s\",\"counts\":{\"sites\":%u,\"attempted\":%u,"
    "\"killed\":%u,\"survived\":%u,\"unresolved\":%u},\"mutants\":[",
    code==2?"incomplete":code?"survivors":"all-killed",s->nsites,s->attempted,
    s->totals[KILLED],s->totals[SURVIVED],s->totals[UNRESOLVED]);
  for (unsigned i=0;i<s->attempted;i++) {
    Trial *t=&s->trials[i];
    if (i) fputc(',',out);
    fprintf(out,"{\"candidate\":\"%s\",\"verdict\":\"%s\",\"edits\":[",
            t->digest.tag,verdicts[t->verdict]);
    for (int k=0;k<t->n;k++) {
      const Site *site=t->edits[k].site;
      if (k) fputc(',',out);
      fprintf(out,"{\"definition\":\"%s\",\"site\":%u,\"line\":%u,\"column\":%u,"
        "\"family\":\"%s\",\"from\":\"%s\",\"to\":\"%s\"}",
        site->definition,site->offset,site->line,site->col,site->family,site->old,t->edits[k].to);
    }
    fputs("],\"runs\":",out);
    readings(out,s,&t->runs);
    fputc('}',out);
  }
  fprintf(out,"],\"plan\":\"%s\",\"cargo\":",s->plan_hash.tag); plan_json(out,s);
  fputs("}\n",out);
  return close_ok(out);
}

int report(Session *s) {
  Bytes cert={0},b={0};
  int code=2;
  int verdict=s->attempted!=s->planned || s->totals[UNRESOLVED]?2:s->totals[SURVIVED]?1:0;
  if (!proof(s,&cert) || !encode(s,&b,digest(cert),verdict))
    diagnostic("cannot replay trial outcomes in repair-lang");
  else if (!stable(s)) diagnostic("Git snapshot changed before reporting");
  else if ((s->o.evidence && !write_fresh(s->o.evidence,cert)) ||
           (s->o.output && !write_fresh(s->o.output,b)))
    diagnostic("output paths must name distinct new files");
  else if (fwrite(b.data,1,b.len,stdout)==b.len && !fflush(stdout)) code=verdict;
  drop(&cert);
  drop(&b);
  return code;
}
