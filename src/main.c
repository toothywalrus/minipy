/* minipy: a small Python, written in C one piece at a time.
 *
 * At lesson 22 it runs programs whose values are objects: ints of any size,
 * floats, strs, lists, tuples, dicts, bools, None and types, with operators
 * found in the types' slots.
 *   minipy file.py                run the program: compile it and run the bytecode
 *   minipy --walk file.py         run it by walking the tree, as before lesson 22
 *   minipy --refs file.py         run it, then report the objects left alive
 *   minipy --gc-stats file.py     run it, then report the cycle collector's work
 *   minipy --trace-eval file.py   the evaluator's steps as JSON
 *   minipy --trace-heap file.py   the objects and their counts as JSON
 *   minipy --trace-ops file.py    how each binary operator finds its function
 *   minipy --trace-int file.py    the digit loops of big ints, as JSON
 *   minipy --trace-str file.py    how strs are built and hashed, as JSON
 *   minipy --trace-list file.py   how lists and tuples hold their items
 *   minipy --trace-dict file.py   how dicts find, add and delete keys
 *   minipy --trace-names file.py  the dict that holds the variables
 *   minipy --trace-gc file.py     the containers and their references
 *   minipy --trace-collect file.py  each step of the cycle collector
 *   minipy --trace-gens file.py   the containers in their generations
 *   minipy --alloc-stats file.py  run it, then report the allocator's work
 *   minipy --trace-pool file.py   the allocator's pools and their blocks
 * It can turn a list of instructions into a code object and list that:
 *   minipy --asm file.asm         the code object's instructions
 *   minipy --run-asm file.asm     run it
 *   minipy --trace-vm file.py     each instruction and the stack, as JSON
 * and compile a program into one:
 *   minipy --dis file.py          the compiled program
 *   minipy --codegen file.py      the compiler's list before assembly
 *   minipy --trace-compile file.py  the same, one instruction at a time, as JSON
 * and it can show each stage before that:
 *   minipy --tokens file.py       one token per line, in the format of
 *                                 `python3 -m tokenize -e`
 *   minipy --trace file.py        the tokenizer's steps as JSON
 *   minipy --ast file.py          the syntax tree, as ast.dump(indent=2)
 *   minipy --ast-attrs file.py    the same with positions, as
 *                                 ast.dump(indent=2, include_attributes=True)
 *   minipy --trace-expr file.py   the expression parser's steps as JSON
 *   minipy --trace-stmt file.py   the statement parser's steps as JSON
 *   minipy --decisions file.py    the parser's choices, one per line
 *   minipy --trace-decide file.py the parser's choices as JSON
 */
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "asm.h"
#include "compile.h"
#include "comptrace.h"
#include "parser.h"
#include "ptrace.h"
#include "strace.h"
#include "dtrace.h"
#include "etrace.h"
#include "htrace.h"
#include "otrace.h"
#include "itrace.h"
#include "utrace.h"
#include "ltrace.h"
#include "mtrace.h"
#include "gtrace.h"
#include "ctrace.h"
#include "gentrace.h"
#include "pooltrace.h"
#include "gc.h"
#include "eval.h"
#include "tokenizer.h"
#include "trace.h"
#include "vm.h"
#include "vtrace.h"

/* The file's bytes, with "\r\n" read as "\n", a final '\n' added if it was
   missing, and a NUL after that. */
static char *read_source(const char *path, int *len, bool *implicit_newline)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        perror(path);
        return NULL;
    }
    size_t cap = 4096, n = 0;
    char *buf = malloc(cap);
    int c;
    while (buf && (c = getc(f)) != EOF) {
        if (n + 2 >= cap)
            buf = realloc(buf, cap *= 2);
        if (buf && !(c == '\n' && n > 0 && buf[n - 1] == '\r'))
            buf[n++] = (char)c;
        else if (buf)
            buf[n - 1] = '\n';
    }
    fclose(f);
    if (!buf) {
        perror("minipy");
        return NULL;
    }
    if (memchr(buf, '\0', n)) {
        fprintf(stderr, "%s: error: source code cannot contain null bytes\n", path);
        free(buf);
        return NULL;
    }
    *implicit_newline = n > 0 && buf[n - 1] != '\n';
    if (*implicit_newline)
        buf[n++] = '\n';
    buf[n] = '\0';
    *len = (int)n;
    return buf;
}

/* Python's repr() of the token's text, which is what tokenize prints. */
static void repr(char *out, const char *s, int len)
{
    char quote = memchr(s, '\'', (size_t)len) && !memchr(s, '"', (size_t)len) ? '"' : '\'';
    *out++ = quote;
    for (int i = 0; i < len; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c == quote || c == '\\') {
            *out++ = '\\';
            *out++ = (char)c;
        } else if (c == '\n' || c == '\t' || c == '\r') {
            *out++ = '\\';
            *out++ = c == '\n' ? 'n' : c == '\t' ? 't' : 'r';
        } else if (c < 0x20 || c == 0x7f) {
            out += snprintf(out, 5, "\\x%02x", c);
        } else {
            *out++ = (char)c;
        }
    }
    *out++ = quote;
    *out = '\0';
}

/* Characters, not bytes, so padding matches Python's for UTF-8 text. */
static int width(const char *s)
{
    int w = 0;
    for (; *s; s++)
        if (((unsigned char)*s & 0xC0) != 0x80)
            w++;
    return w;
}

static void print_token(const Token *tok)
{
    char pos[64];
    char *text = malloc((size_t)tok->len * 4 + 3);
    if (!text) {
        perror("minipy");
        exit(2);
    }
    snprintf(pos, sizeof pos, "%d,%d-%d,%d:", tok->line, tok->col, tok->end_line, tok->end_col);
    repr(text, tok->start, tok->len);
    printf("%-20s%-15s%s%*s\n", pos, token_name(tok->type), text,
           width(text) < 15 ? 15 - width(text) : 0, "");
    free(text);
}

static int usage(void)
{
    fputs("usage: minipy FILE.py\n"
          "       minipy --refs FILE.py\n"
          "       minipy --gc-stats FILE.py\n"
          "       minipy --trace-eval FILE.py\n"
          "       minipy --trace-heap FILE.py\n"
          "       minipy --trace-ops FILE.py\n"
          "       minipy --trace-int FILE.py\n"
          "       minipy --trace-str FILE.py\n"
          "       minipy --trace-list FILE.py\n"
          "       minipy --trace-dict FILE.py\n"
          "       minipy --trace-names FILE.py\n"
          "       minipy --trace-gc FILE.py\n"
          "       minipy --trace-collect FILE.py\n"
          "       minipy --trace-gens FILE.py\n"
          "       minipy --alloc-stats FILE.py\n"
          "       minipy --trace-pool FILE.py\n"
          "       minipy --asm FILE.asm\n"
          "       minipy --walk FILE.py\n"
          "       minipy --walk-refs FILE.py\n"
          "       minipy --run-asm FILE.asm\n"
          "       minipy --trace-vm FILE.py\n"
          "       minipy --dis FILE.py\n"
          "       minipy --codegen FILE.py\n"
          "       minipy --trace-compile FILE.py\n"
          "       minipy --tokens FILE.py\n"
          "       minipy --trace FILE.py\n"
          "       minipy --ast FILE.py\n"
          "       minipy --ast-attrs FILE.py\n"
          "       minipy --trace-expr FILE.py\n"
          "       minipy --trace-stmt FILE.py\n"
          "       minipy --decisions FILE.py\n"
          "       minipy --trace-decide FILE.py\n"
          "This is minipy at lesson 22: the evaluation loop.\n", stderr);
    return 2;
}

/* --tokens and --trace: the tokenizer alone. */
static int tokenize(const char *path, char *src, int len, bool implicit_newline, bool trace)
{
    Tokenizer t;
    Trace tr;
    tokenizer_init(&t, src, len, implicit_newline);
    if (trace) {
        trace_begin(&tr, stdout, src, len);
        t.hook = trace_step;
        t.hook_ctx = &tr;
    }
    for (;;) {
        Token tok = next_token(&t);
        if (tok.type == TOK_ERRORTOKEN)
            break;
        if (!trace)
            print_token(&tok);
        if (tok.type == TOK_ENDMARKER)
            break;
    }
    if (trace)
        trace_end(&tr);
    fflush(stdout);
    if (t.error)
        fprintf(stderr, "%s:%d:%d: error: %s\n", path, t.error_line, t.error_col + 1, t.error);
    return t.error ? 1 : 0;
}

/* --ast, --ast-attrs, and the parser's traces. */
static int parse(const char *path, char *src, int len, bool implicit_newline,
                 const char *mode)
{
    Tokenizer t;
    Parser p;
    Arena arena;
    PTrace ptr;
    STrace str;
    DTrace dtr;
    bool trace_expr = strcmp(mode, "--trace-expr") == 0;
    bool trace_stmt = strcmp(mode, "--trace-stmt") == 0;
    bool decisions = strcmp(mode, "--decisions") == 0;
    bool trace_decide = strcmp(mode, "--trace-decide") == 0;
    arena_init(&arena);
    tokenizer_init(&t, src, len, implicit_newline);
    parser_init(&p, &t, &arena);
    if (trace_expr) {
        ptrace_begin(&ptr, stdout, src, len, implicit_newline);
        p.hook = ptrace_step;
        p.hook_ctx = &ptr;
    } else if (trace_stmt) {
        strace_begin(&str, stdout, src, len, implicit_newline);
        p.hook = strace_step;
        p.hook_ctx = &str;
    } else if (decisions || trace_decide) {
        dtrace_begin(&dtr, stdout, trace_decide, src, len, implicit_newline);
        p.hook = dtrace_step;
        p.hook_ctx = &dtr;
    }
    Module *m = parse_module(&p);
    if (trace_expr)
        ptrace_end(&ptr);
    else if (trace_stmt)
        strace_end(&str);
    else if (decisions || trace_decide)
        dtrace_end(&dtr, &p);
    else if (m)
        ast_dump(stdout, m, strcmp(mode, "--ast-attrs") == 0);
    fflush(stdout);
    if (p.error)
        fprintf(stderr, "%s:%d:%d: error: %s\n", path, p.error_line, p.error_col + 1, p.error);
    arena_free(&arena);
    return p.error ? 1 : 0;
}

typedef enum { RUN_PLAIN, RUN_REFS, RUN_WALK, RUN_WALK_REFS, RUN_TRACE_VM, RUN_TRACE_EVAL, RUN_TRACE_HEAP, RUN_TRACE_OPS,
               RUN_TRACE_INT, RUN_TRACE_STR,
               RUN_TRACE_LIST, RUN_TRACE_DICT, RUN_TRACE_NAMES, RUN_TRACE_GC,
               RUN_TRACE_COLLECT, RUN_GC_STATS, RUN_TRACE_GENS, RUN_ALLOC_STATS,
               RUN_TRACE_POOL } RunMode;

/* --gc-stats: what the collections of each generation did while the
   program ran, before the collection at its end. */
static void gc_stats_report(FILE *out)
{
    for (int i = 0; i < NUM_GENERATIONS; i++)
        fprintf(out, "[gc] generation %d: %" PRId64 " collection%s, %" PRId64 " examined, %"
                PRId64 " unreachable\n", i, gc_stats[i].collections,
                gc_stats[i].collections == 1 ? "" : "s", gc_stats[i].examined,
                gc_stats[i].collected);
}

/* The modes that run bytecode; the other traces follow the tree walker. */
static bool runs_bytecode(RunMode mode)
{
    return mode == RUN_PLAIN || mode == RUN_REFS || mode == RUN_TRACE_VM ||
           mode == RUN_GC_STATS || mode == RUN_ALLOC_STATS;
}

/* Run the program: parse it, check that minipy can run all of it, then
   compile it and run the code, or walk the tree. */
static int run(const char *path, char *src, int len, bool implicit_newline, RunMode mode)
{
    Tokenizer t;
    Parser p;
    Arena arena;
    Eval ev;
    ETrace etr;
    HTrace htr;
    OTrace otr;
    ITrace itr;
    UTrace utr;
    LTrace ltr;
    MTrace mtr;
    GTrace gtr;
    CTrace ctr;
    NTrace ntr;
    ATrace atr;
    arena_init(&arena);
    tokenizer_init(&t, src, len, implicit_newline);
    parser_init(&p, &t, &arena);
    eval_init(&ev, stdout);
    Module *m = parse_module(&p);
    if (!m) {
        fprintf(stderr, "%s:%d:%d: error: %s\n", path, p.error_line, p.error_col + 1, p.error);
        arena_free(&arena);
        if (mode == RUN_REFS || mode == RUN_WALK_REFS)
            refs_report(stderr);
        return 1;
    }
    bool checked = eval_check(&ev, m);
    if (checked) {
        if (mode == RUN_TRACE_EVAL) {
            etrace_begin(&etr, stdout, src);
            ev.out = NULL;      /* the trace is the output */
            ev.hook = etrace_step;
            ev.hook_ctx = &etr;
        }
        if (mode == RUN_TRACE_OPS) {
            otrace_begin(&otr, stdout, src);
            ev.out = NULL;
            ev.hook = otrace_eval_step;
            ev.hook_ctx = &otr;
        }
        if (mode == RUN_TRACE_INT) {
            itrace_begin(&itr, stdout, src);
            ev.out = NULL;
            ev.hook = itrace_eval_step;
            ev.hook_ctx = &itr;
        }
        if (mode == RUN_TRACE_STR) {
            utrace_begin(&utr, stdout, src);
            ev.out = NULL;
            ev.hook = utrace_eval_step;
            ev.hook_ctx = &utr;
        }
        if (mode == RUN_TRACE_LIST) {
            ltrace_begin(&ltr, stdout, src);
            ev.out = NULL;
            ev.hook = ltrace_eval_step;
            ev.hook_ctx = &ltr;
        }
        if (mode == RUN_TRACE_DICT || mode == RUN_TRACE_NAMES) {
            if (mode == RUN_TRACE_NAMES) {
                mtrace_begin_names(&mtr, stdout, src, &ev);
                ev.trace_globals = true;
            } else {
                mtrace_begin(&mtr, stdout, src);
            }
            ev.out = NULL;
            ev.hook = mtrace_eval_step;
            ev.hook_ctx = &mtr;
        }
        if (mode == RUN_TRACE_COLLECT) {
            ctrace_begin(&ctr, stdout, &ev);
            ev.out = NULL;
        }
        if (mode == RUN_TRACE_GENS) {
            ntrace_begin(&ntr, stdout, src, &ev);
            ev.out = NULL;
            ev.hook = ntrace_eval_step;
            ev.hook_ctx = &ntr;
        }
        if (mode == RUN_TRACE_POOL) {
            atrace_begin(&atr, stdout, src, &ev);
            ev.out = NULL;
            ev.hook = atrace_eval_step;
            ev.hook_ctx = &atr;
        }
        if (mode == RUN_TRACE_GC) {
            gtrace_begin(&gtr, stdout, src);
            ev.out = NULL;
            ev.hook = gtrace_eval_step;
            ev.hook_ctx = &gtr;
        }
        if (mode == RUN_TRACE_HEAP) {
            htrace_begin(&htr, stdout, src);
            ev.out = NULL;
            ev.hook = htrace_step;
            ev.hook_ctx = &htr;
        }
        if (runs_bytecode(mode)) {
            Code code;
            VTrace vtr;
            code_init(&code);
            compile_module(&code, m, ev.imports, NULL, NULL, NULL);
            if (mode == RUN_TRACE_VM) {
                vtrace_begin(&vtr, stdout, src, &code);
                ev.out = NULL;
            }
            vm_run(&ev, &code, mode == RUN_TRACE_VM ? vtrace_step : NULL, &vtr);
            if (mode == RUN_TRACE_VM)
                vtrace_end(&vtr, &ev);
            code_free(&code);
        } else {
            eval_module(&ev, m);
        }
        if (mode == RUN_TRACE_EVAL) {
            etrace_end(&etr, &ev);
            ev.hook = NULL;
        }
        if (mode == RUN_TRACE_POOL) {
            atrace_end(&atr);
            ev.hook = NULL;
        }
        if (mode == RUN_TRACE_OPS) {
            otrace_end(&otr, &ev);
            ev.hook = NULL;
        }
        if (mode == RUN_TRACE_INT) {
            itrace_end(&itr, &ev);
            ev.hook = NULL;
        }
        if (mode == RUN_TRACE_STR) {
            utrace_end(&utr, &ev);
            ev.hook = NULL;
        }
        if (mode == RUN_TRACE_LIST) {
            ltrace_end(&ltr, &ev);
            ev.hook = NULL;
        }
        if (mode == RUN_TRACE_DICT || mode == RUN_TRACE_NAMES) {
            mtrace_end(&mtr, &ev);
            ev.trace_globals = false;
            ev.hook = NULL;
        }
    }
    fflush(stdout);
    if (ev.error)
        fprintf(stderr, "%s:%d:%d: error: %s\n", path, ev.error_line, ev.error_col + 1, ev.error);
    int status = ev.error ? 1 : 0;
    eval_free(&ev);
    if (mode == RUN_TRACE_HEAP && ev.hook)
        htrace_end(&htr, &ev);
    if (mode == RUN_TRACE_GC && ev.hook)
        gtrace_end(&gtr, &ev);
    if (mode == RUN_GC_STATS)
        gc_stats_report(stderr);
    /* A last collection frees the cycles the program left, as CPython
       collects while it shuts down, so that --refs can check that nothing
       else is left. */
    if (mode == RUN_TRACE_COLLECT && checked)
        ctrace_ending(&ctr);
    if (mode == RUN_TRACE_GENS && checked)
        ntrace_ending(&ntr);
    gc_collect();
    if (mode == RUN_TRACE_COLLECT && checked)
        ctrace_end(&ctr);
    if (mode == RUN_TRACE_GENS && checked)
        ntrace_end(&ntr);
    eval_clear_interned();
    arena_free(&arena);
    if (mode == RUN_REFS || mode == RUN_WALK_REFS)
        refs_report(stderr);
    if (mode == RUN_ALLOC_STATS)
        alloc_stats_report(stderr);
    return status;
}

/* --asm: assemble a list of instructions and list the code object.
   --run-asm: run it. */
static int assembler(const char *path, const char *src, bool run_it)
{
    Code code;
    const char *error;
    int line;
    objects_init();
    code_init(&code);
    bool ok = asm_text(&code, src, &error, &line);
    if (ok && !run_it)
        code_dis(stdout, &code);
    if (!ok)
        fprintf(stderr, "%s:%d: error: %s\n", path, line, error);
    if (ok && run_it) {
        Eval ev;
        eval_init(&ev, stdout);
        ok = vm_run(&ev, &code, NULL, NULL);
        fflush(stdout);
        if (!ok)
            fprintf(stderr, "%s:%d: error: %s\n", path, ev.error_line, ev.error);
        eval_free(&ev);
    }
    fflush(stdout);
    code_free(&code);
    gc_collect();
    eval_clear_interned();
    return ok ? 0 : 1;
}

/* --dis, --codegen and --trace-compile: parse, check and compile, without
   running. */
static int compiler(const char *path, char *src, int len, bool implicit_newline, bool codegen,
                    bool trace)
{
    Tokenizer t;
    Parser p;
    Arena arena;
    Eval ev;
    Code code;
    int status = 0;
    arena_init(&arena);
    tokenizer_init(&t, src, len, implicit_newline);
    parser_init(&p, &t, &arena);
    eval_init(&ev, NULL);
    code_init(&code);
    Module *m = parse_module(&p);
    if (!m) {
        fprintf(stderr, "%s:%d:%d: error: %s\n", path, p.error_line, p.error_col + 1, p.error);
        status = 1;
    } else if (!eval_check(&ev, m)) {
        fprintf(stderr, "%s:%d:%d: error: %s\n", path, ev.error_line, ev.error_col + 1, ev.error);
        status = 1;
    } else {
        CompileTrace tr;
        if (trace)
            compile_trace_begin(&tr, stdout, src);
        compile_module(&code, m, ev.imports, codegen ? stdout : NULL,
                       trace ? compile_trace_step : NULL, &tr);
        if (trace)
            compile_trace_end(&tr);
        else if (!codegen)
            code_dis(stdout, &code);
    }
    code_free(&code);
    eval_free(&ev);
    eval_clear_interned();
    arena_free(&arena);
    return status;
}

int main(int argc, char **argv)
{
    if (argc == 2 && argv[1][0] != '-') {
        int len;
        bool implicit_newline;
        char *src = read_source(argv[1], &len, &implicit_newline);
        if (!src)
            return 1;
        int status = run(argv[1], src, len, implicit_newline, RUN_PLAIN);
        free(src);
        return status;
    }
    if (argc != 3)
        return usage();
    const char *mode = argv[1];
    bool trace_eval = strcmp(mode, "--trace-eval") == 0;
    bool refs = strcmp(mode, "--refs") == 0;
    bool trace_heap = strcmp(mode, "--trace-heap") == 0;
    bool trace_ops = strcmp(mode, "--trace-ops") == 0;
    bool trace_int = strcmp(mode, "--trace-int") == 0;
    bool trace_str = strcmp(mode, "--trace-str") == 0;
    bool trace_list = strcmp(mode, "--trace-list") == 0;
    bool trace_dict = strcmp(mode, "--trace-dict") == 0;
    bool trace_names = strcmp(mode, "--trace-names") == 0;
    bool trace_gc = strcmp(mode, "--trace-gc") == 0;
    bool trace_collect = strcmp(mode, "--trace-collect") == 0;
    bool stats = strcmp(mode, "--gc-stats") == 0;
    bool trace_gens = strcmp(mode, "--trace-gens") == 0;
    bool alloc_stats = strcmp(mode, "--alloc-stats") == 0;
    bool trace_pool = strcmp(mode, "--trace-pool") == 0;
    bool asm_mode = strcmp(mode, "--asm") == 0;
    bool walk = strcmp(mode, "--walk") == 0, walk_refs = strcmp(mode, "--walk-refs") == 0;
    bool trace_vm = strcmp(mode, "--trace-vm") == 0, run_asm = strcmp(mode, "--run-asm") == 0;
    bool trace_compile = strcmp(mode, "--trace-compile") == 0;
    bool dis = strcmp(mode, "--dis") == 0, codegen = strcmp(mode, "--codegen") == 0;
    bool tokens = strcmp(mode, "--tokens") == 0;
    bool trace = strcmp(mode, "--trace") == 0;
    bool parser = strcmp(mode, "--ast") == 0 || strcmp(mode, "--ast-attrs") == 0 ||
                  strcmp(mode, "--trace-expr") == 0 || strcmp(mode, "--trace-stmt") == 0 ||
                  strcmp(mode, "--decisions") == 0 || strcmp(mode, "--trace-decide") == 0;
    if (!tokens && !trace && !parser && !trace_eval && !refs && !trace_heap && !trace_ops &&
        !trace_int && !trace_str && !trace_list && !trace_dict && !trace_names && !trace_gc &&
        !trace_collect && !stats && !trace_gens && !alloc_stats && !trace_pool && !asm_mode &&
        !dis && !codegen && !trace_compile && !walk &&
        !walk_refs && !trace_vm && !run_asm)
        return usage();

    const char *path = argv[2];
    int len;
    bool implicit_newline;
    char *src = read_source(path, &len, &implicit_newline);
    if (!src)
        return 1;
    int status = trace_eval ? run(path, src, len, implicit_newline, RUN_TRACE_EVAL)
                 : refs ? run(path, src, len, implicit_newline, RUN_REFS)
                 : trace_heap ? run(path, src, len, implicit_newline, RUN_TRACE_HEAP)
                 : trace_ops ? run(path, src, len, implicit_newline, RUN_TRACE_OPS)
                 : trace_int ? run(path, src, len, implicit_newline, RUN_TRACE_INT)
                 : trace_str ? run(path, src, len, implicit_newline, RUN_TRACE_STR)
                 : trace_list ? run(path, src, len, implicit_newline, RUN_TRACE_LIST)
                 : trace_dict ? run(path, src, len, implicit_newline, RUN_TRACE_DICT)
                 : trace_names ? run(path, src, len, implicit_newline, RUN_TRACE_NAMES)
                 : trace_gc ? run(path, src, len, implicit_newline, RUN_TRACE_GC)
                 : trace_collect ? run(path, src, len, implicit_newline, RUN_TRACE_COLLECT)
                 : stats ? run(path, src, len, implicit_newline, RUN_GC_STATS)
                 : trace_gens ? run(path, src, len, implicit_newline, RUN_TRACE_GENS)
                 : alloc_stats ? run(path, src, len, implicit_newline, RUN_ALLOC_STATS)
                 : trace_pool ? run(path, src, len, implicit_newline, RUN_TRACE_POOL)
                 : walk ? run(path, src, len, implicit_newline, RUN_WALK)
                 : walk_refs ? run(path, src, len, implicit_newline, RUN_WALK_REFS)
                 : trace_vm ? run(path, src, len, implicit_newline, RUN_TRACE_VM)
                 : asm_mode || run_asm ? assembler(path, src, run_asm)
                 : dis || codegen || trace_compile
                     ? compiler(path, src, len, implicit_newline, codegen, trace_compile)
                 : parser ? parse(path, src, len, implicit_newline, mode)
                          : tokenize(path, src, len, implicit_newline, trace);
    free(src);
    return status;
}
