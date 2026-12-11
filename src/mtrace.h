/* --trace-dict and --trace-names: how dicts keep their keys, as JSON in the shape of the
 * course's "pyc-dict" step-through widget. A frame is drawn after each
 * top-level statement that makes, reads or changes a dict, or assigns a
 * name: for each dict a variable names, its header, its keys object's
 * header, the index table slot by slot, and the entries array, the spare
 * entries drawn empty. The caption says what the dict code did while the
 * statement ran, from its own hook: the slots each search looked at and
 * what they held, an entry added, replaced or deleted, a table rebuilt.
 * It describes the first MTRACE_EVENTS steps and counts the rest.
 */
#ifndef MINIPY_MTRACE_H
#define MINIPY_MTRACE_H

#include <stdio.h>
#include "eval.h"

#define MTRACE_EVENTS 6
#define MTRACE_OBJECTS 8
#define MTRACE_KEYTEXT 24       /* a key's repr, cut short, for the captions */

typedef struct {
    DictStep step;              /* step.dict is NULL once the dict is freed */
    int log2;                   /* the dict's table size at the time, 0: none */
    char key[MTRACE_KEYTEXT];   /* repr of the key at the time */
    char entry_keys[DICT_PROBES][MTRACE_KEYTEXT];  /* the key in each probed entry */
} MEvent;

typedef struct {
    const Object *o;
    int64_t used, refcnt, nentries, usable;
    int log2_size;              /* 0: no table */
    int64_t *indices;           /* a copy of the table, to mark changes */
    const Object **keys, **values;  /* the entries' pointers, likewise */
} MSeen;

typedef struct {
    FILE *out;
    const char *src;
    int depth;                  /* statements entered and not yet left */
    const Stmt *stmt;           /* the top-level statement running */
    MEvent events[MTRACE_EVENTS];
    int nevents;
    int dropped;                /* steps past MTRACE_EVENTS, only counted */
    MSeen seen[MTRACE_OBJECTS]; /* how each dict looked in the last frame */
    int nseen;
    int frames;
    const Object *globals;      /* --trace-names: draw only this dict, the
                                   variables, and only its steps */
} MTrace;

void mtrace_begin(MTrace *tr, FILE *out, const char *src);
/* --trace-names: the same, for the dict that holds the variables. */
void mtrace_begin_names(MTrace *tr, FILE *out, const char *src, const Eval *ev);
void mtrace_eval_step(void *ctx, const Eval *ev, const EStep *step);
void mtrace_end(MTrace *tr, const Eval *ev);

#endif
