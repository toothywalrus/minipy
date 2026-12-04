/* The tokenizer: source bytes in, one token per call out.
 *
 * The parser pulls tokens with next_token(). Indentation becomes INDENT and
 * DEDENT tokens, newlines inside brackets disappear, and comments and blank
 * lines produce nothing at all.
 */
#ifndef MINIPY_TOKENIZER_H
#define MINIPY_TOKENIZER_H

#include <stdbool.h>
#include "token.h"

#define MAX_INDENT 100      /* indentation levels, as CPython's MAXINDENT */
#define MAX_NESTING 200     /* open brackets, as CPython's MAXLEVEL */

/* What the tokenizer just did, for --trace. Only trace.c looks at these. */
typedef enum {
    STEP_TOKEN,     /* returned a token */
    STEP_MEASURE,   /* measured the indentation of a logical line */
    STEP_BLANK,     /* skipped a line holding only spaces and a comment */
    STEP_JOIN,      /* skipped a newline inside brackets */
    STEP_ERROR      /* stopped with an error */
} StepKind;

typedef struct Tokenizer Tokenizer;

/* What kind of error stopped the tokenizer, for the parser, which reports
   the three kinds differently (as CPython does). */
typedef enum {
    TOKERR_SYNTAX,      /* an error in the source, like an unterminated string */
    TOKERR_UNCLOSED,    /* the input ended inside a bracket */
    TOKERR_CHAR,        /* a printable character that is no token, like $ */
    TOKERR_DEDENT       /* a dedent to a column that matches no outer level */
} TokError;

typedef struct {
    StepKind kind;
    Token token;        /* STEP_TOKEN */
    int line;           /* the source line the step is about */
    int col;            /* STEP_MEASURE: its indentation; JOIN: the newline */
    int old_depth;      /* STEP_MEASURE: stack depth before the comparison */
} Step;

typedef void (*StepHook)(void *ctx, const Tokenizer *t, const Step *step);

struct Tokenizer {
    const char *src;            /* the first byte of the source */
    const char *cur;            /* next byte to read */
    const char *end;            /* the NUL after the last byte */
    const char *line_start;     /* first byte of the current line */
    int line;
    bool at_line_start;         /* the next token starts a logical line */
    bool implicit_newline;      /* we added the source's final '\n' */

    int indents[MAX_INDENT];    /* the indentation stack; indents[0] is 0 */
    int depth;                  /* index of the top of the stack */
    int pending;                /* INDENTs (> 0) or DEDENTs (< 0) owed */

    char brackets[MAX_NESTING]; /* the open brackets, innermost last */
    int bracket_line[MAX_NESTING], bracket_col[MAX_NESTING];
    int nesting;

    const char *error;          /* set once; then every token is ERRORTOKEN */
    char error_buf[160];
    int error_line, error_col;
    TokError error_kind;

    StepHook hook;              /* optional, for --trace */
    void *hook_ctx;
};

/* src must end with '\n' (unless empty) followed by a NUL; main.c sees to
   it. implicit_newline says whether that '\n' was added to the file. */
void tokenizer_init(Tokenizer *t, const char *src, int len, bool implicit_newline);
Token next_token(Tokenizer *t);

/* Whether a NAME token is one of Python's 35 keywords, like `if`. */
bool token_is_keyword(const Token *tok);

#endif
