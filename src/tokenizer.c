/* The tokenizer. See tokenizer.h for the interface.
 *
 * The structure follows CPython's Parser/lexer/lexer.c: at the start of each
 * logical line, measure the indentation and work out how many INDENT or
 * DEDENT tokens are owed; hand those out one per call; then scan one token.
 */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "tokenizer.h"

#define AS_NAME(name, text) #name,
static const char *const names[] = { TOKEN_TYPES(AS_NAME) };
#undef AS_NAME
#define AS_TEXT(name, text) text,
static const char *const texts[] = { TOKEN_TYPES(AS_TEXT) };
#undef AS_TEXT

const char *token_name(TokenType type) { return names[type]; }
const char *token_text(TokenType type) { return texts[type]; }

bool token_is_keyword(const Token *tok)
{
    static const char *const kw[] = {
        "False", "None", "True", "and", "as", "assert", "async", "await",
        "break", "class", "continue", "def", "del", "elif", "else", "except",
        "finally", "for", "from", "global", "if", "import", "in", "is",
        "lambda", "nonlocal", "not", "or", "pass", "raise", "return", "try",
        "while", "with", "yield",
    };
    if (tok->type != TOK_NAME)
        return false;
    for (size_t i = 0; i < sizeof kw / sizeof kw[0]; i++)
        if ((int)strlen(kw[i]) == tok->len && memcmp(kw[i], tok->start, (size_t)tok->len) == 0)
            return true;
    return false;
}

void tokenizer_init(Tokenizer *t, const char *src, int len, bool implicit_newline)
{
    memset(t, 0, sizeof *t);
    t->src = t->cur = t->line_start = src;
    t->end = src + len;
    t->line = 1;
    t->at_line_start = true;
    t->implicit_newline = implicit_newline;
}

/* ------------------------------------------------------------ helpers */

static bool is_digit(char c) { return c >= '0' && c <= '9'; }
static bool is_name_start(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}
static bool is_name_char(char c) { return is_name_start(c) || is_digit(c); }

static int column(const Tokenizer *t, const char *p) { return (int)(p - t->line_start); }

static void step(Tokenizer *t, Step s)
{
    if (t->hook)
        t->hook(t->hook_ctx, t, &s);
}

static Token make(const Tokenizer *t, TokenType type, const char *start, const char *stop)
{
    return (Token){ type, start, (int)(stop - start),
                    t->line, column(t, start), t->line, column(t, stop) };
}

static Token emit(Tokenizer *t, Token tok)
{
    step(t, (Step){ .kind = STEP_TOKEN, .token = tok, .line = tok.line });
    return tok;
}

static Token error_token(const Tokenizer *t)
{
    return (Token){ TOK_ERRORTOKEN, t->cur, 0,
                    t->error_line, t->error_col, t->error_line, t->error_col };
}

/* Lets GCC and Clang check fail_at's format string; plain C11 otherwise. */
#if defined(__GNUC__)
#define PRINTF_LIKE(fmt, args) __attribute__((format(printf, fmt, args)))
#else
#define PRINTF_LIKE(fmt, args)
#endif

/* Record the first error and return ERRORTOKEN; col is 0-based. */
PRINTF_LIKE(4, 5)
static Token fail_at(Tokenizer *t, int line, int col, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(t->error_buf, sizeof t->error_buf, fmt, ap);
    va_end(ap);
    t->error = t->error_buf;
    t->error_line = line;
    t->error_col = col;
    step(t, (Step){ .kind = STEP_ERROR, .line = line, .col = col });
    return error_token(t);
}

static void next_line(Tokenizer *t)
{
    t->cur++;                   /* past the '\n' */
    t->line++;
    t->line_start = t->cur;
}

/* -------------------------------------------------------- indentation */

/* At the start of a logical line: skip lines holding only spaces and a
   comment, measure the indentation of the next one and compare it with the
   stack. Deeper: push it and owe one INDENT. Shallower: pop every level
   deeper than it, owing a DEDENT for each, and it must then equal the top. */
static bool indentation(Tokenizer *t)
{
    int col;
    for (;;) {
        col = 0;
        while (*t->cur == ' ') {
            t->cur++;
            col++;
        }
        if (*t->cur == '\t') {
            fail_at(t, t->line, col, "tabs in indentation are not supported");
            return false;
        }
        if (*t->cur == '#')
            while (t->cur < t->end && *t->cur != '\n')
                t->cur++;
        if (*t->cur != '\n')
            break;              /* a token, or the end of the input */
        step(t, (Step){ .kind = STEP_BLANK, .line = t->line });
        next_line(t);
    }

    int old_depth = t->depth;
    if (col > t->indents[t->depth]) {
        if (t->depth + 1 >= MAX_INDENT) {
            fail_at(t, t->line, col, "too many levels of indentation");
            return false;
        }
        t->indents[++t->depth] = col;
        t->pending = 1;
    } else {
        while (t->depth > 0 && col < t->indents[t->depth]) {
            t->depth--;
            t->pending--;
        }
    }
    step(t, (Step){ .kind = STEP_MEASURE, .line = t->line, .col = col,
                    .old_depth = old_depth });
    if (col != t->indents[t->depth]) {
        fail_at(t, t->line, col,
                "unindent does not match any outer indentation level");
        t->error_kind = TOKERR_DEDENT;
        return false;
    }
    return true;
}

/* ------------------------------------------------------------- tokens */

static Token newline(Tokenizer *t)
{
    Token tok = make(t, TOK_NEWLINE, t->cur, t->cur + 1);
    if (t->implicit_newline && t->cur + 1 == t->end)
        tok.len = 0;            /* the file had no final '\n' */
    emit(t, tok);
    next_line(t);
    t->at_line_start = true;
    return tok;
}

/* f"..", b"..", r"..", u"..", t"..", and pairs like rb"..". */
static bool is_string_prefix(const char *start, const char *stop)
{
    if (stop - start > 2)
        return false;
    for (const char *p = start; p < stop; p++)
        if (!strchr("bBrRuUfFtT", *p))
            return false;
    return true;
}

static Token name(Tokenizer *t)
{
    const char *start = t->cur;
    while (is_name_char(*t->cur))
        t->cur++;
    if ((*t->cur == '"' || *t->cur == '\'') && is_string_prefix(start, t->cur))
        return fail_at(t, t->line, column(t, start), "string prefixes are not supported");
    if ((unsigned char)*t->cur >= 0x80)
        return fail_at(t, t->line, column(t, start), "non-ASCII names are not supported");
    return emit(t, make(t, TOK_NAME, start, t->cur));
}

/* Decimal integers and floats: 7, 3.5, .5, 1., 1e9, 2.5E-3. */
static Token number(Tokenizer *t)
{
    const char *start = t->cur, *p = t->cur;
    int col = column(t, start);
    bool is_float = false;

    if (p[0] == '0' && p[1] && strchr("xXoObB", p[1]))
        return fail_at(t, t->line, col, "hexadecimal, octal and binary literals are not supported");
    while (is_digit(*p))
        p++;
    if (*p == '.') {
        is_float = true;
        p++;
        while (is_digit(*p))
            p++;
    }
    if (*p == 'e' || *p == 'E') {
        const char *q = p + 1;
        if (*q == '+' || *q == '-')
            q++;
        if (!is_digit(*q))      /* at the sign, or else the last digit */
            return fail_at(t, t->line, column(t, q > p + 1 ? q - 1 : p - 1),
                           "invalid decimal literal");
        is_float = true;
        while (is_digit(*q))
            q++;
        p = q;
    }
    if (is_name_char(*p) || (unsigned char)*p >= 0x80) {
        if (*p == 'j' || *p == 'J')
            return fail_at(t, t->line, col, "imaginary literals are not supported");
        if (*p == '_' && is_digit(p[-1]))
            return fail_at(t, t->line, col, "underscores in numbers are not supported");
        /* CPython points at the number's last character. */
        return fail_at(t, t->line, column(t, p - 1), "invalid decimal literal");
    }
    if (!is_float && start[0] == '0')
        for (const char *d = start; d < p; d++)
            if (*d != '0')
                return fail_at(t, t->line, col,
                               "leading zeros in decimal integer literals are not permitted");
    t->cur = p;
    return emit(t, make(t, TOK_NUMBER, start, p));
}

/* '...' and "..." on one line. Escapes are kept as written; turning \n into
   a newline byte is the compiler's job. */
static Token string(Tokenizer *t)
{
    const char *start = t->cur, *p = start + 1;
    char quote = *start;
    int col = column(t, start);

    if (start[1] == quote && start[2] == quote)
        return fail_at(t, t->line, col, "triple-quoted strings are not supported");
    while (*p != quote) {
        if (*p == '\n' || p >= t->end)
            return fail_at(t, t->line, col,
                           "unterminated string literal (detected at line %d)", t->line);
        if (*p == '\\') {
            if (p[1] == '\n')
                return fail_at(t, t->line, column(t, p),
                               "a backslash-newline inside a string is not supported");
            p++;                /* skip the escaped character */
        }
        p++;
    }
    t->cur = p + 1;
    return emit(t, make(t, TOK_STRING, start, t->cur));
}

/* The longest operator spelled at p, or TOK_ERRORTOKEN. */
static TokenType match_operator(const char *p)
{
    for (size_t len = 3; len >= 1; len--)
        for (int type = 0; type < TOK__COUNT; type++) {
            const char *text = texts[type];
            if (text && strlen(text) == len && strncmp(p, text, len) == 0)
                return (TokenType)type;
        }
    return TOK_ERRORTOKEN;
}

static char opener_of(char close)
{
    return close == ')' ? '(' : close == ']' ? '[' : '{';
}

static Token operator(Tokenizer *t)
{
    const char *start = t->cur;
    unsigned char c = (unsigned char)*start;
    int col = column(t, start);
    TokenType type = match_operator(start);

    if (type == TOK_ERRORTOKEN) {
        if (c == '\\')
            return fail_at(t, t->line, col, "line continuation with a backslash is not supported");
        if (c >= 0x80)
            return fail_at(t, t->line, col,
                           "non-ASCII characters outside strings and comments are not supported");
        if (c > ' ' && c < 0x7f) {
            fail_at(t, t->line, col, "invalid character '%c'", c);
            t->error_kind = TOKERR_CHAR;
            return error_token(t);
        }
        return fail_at(t, t->line, col, "invalid character (byte 0x%02x)", c);
    }

    if (c == '(' || c == '[' || c == '{') {
        if (t->nesting >= MAX_NESTING)
            return fail_at(t, t->line, col, "too many nested parentheses");
        t->brackets[t->nesting] = (char)c;
        t->bracket_line[t->nesting] = t->line;
        t->bracket_col[t->nesting] = col;
        t->nesting++;
    } else if (c == ')' || c == ']' || c == '}') {
        if (t->nesting == 0)
            return fail_at(t, t->line, col, "unmatched '%c'", c);
        int i = t->nesting - 1;
        if (t->brackets[i] != opener_of((char)c)) {
            if (t->bracket_line[i] != t->line)
                return fail_at(t, t->line, col,
                               "closing parenthesis '%c' does not match opening parenthesis '%c' on line %d",
                               c, t->brackets[i], t->bracket_line[i]);
            return fail_at(t, t->line, col,
                           "closing parenthesis '%c' does not match opening parenthesis '%c'",
                           c, t->brackets[i]);
        }
        t->nesting--;
    }
    t->cur += strlen(texts[type]);
    return emit(t, make(t, type, start, t->cur));
}

/* --------------------------------------------------------- next_token */

Token next_token(Tokenizer *t)
{
    if (t->error)
        return error_token(t);
    if (t->at_line_start) {
        t->at_line_start = false;
        if (!indentation(t))
            return error_token(t);
    }
    if (t->pending > 0) {
        t->pending--;
        return emit(t, make(t, TOK_INDENT, t->line_start, t->cur));
    }
    if (t->pending < 0) {
        t->pending++;
        return emit(t, make(t, TOK_DEDENT, t->cur, t->cur));
    }

    /* Skip spaces and a comment. Inside brackets a newline is skipped too:
       the logical line goes on, and the next line's indentation is not
       measured. */
    for (;;) {
        while (*t->cur == ' ' || *t->cur == '\t')
            t->cur++;
        if (*t->cur == '#')
            while (t->cur < t->end && *t->cur != '\n')
                t->cur++;
        if (*t->cur != '\n' || t->nesting == 0)
            break;
        step(t, (Step){ .kind = STEP_JOIN, .line = t->line, .col = column(t, t->cur) });
        next_line(t);
    }

    char c = *t->cur;
    if (t->cur >= t->end) {
        if (t->nesting > 0) {
            int i = t->nesting - 1;
            fail_at(t, t->bracket_line[i], t->bracket_col[i],
                    "'%c' was never closed", t->brackets[i]);
            t->error_kind = TOKERR_UNCLOSED;
            return error_token(t);
        }
        return emit(t, make(t, TOK_ENDMARKER, t->cur, t->cur));
    }
    if (c == '\n')
        return newline(t);
    if (is_name_start(c))
        return name(t);
    if (is_digit(c) || (c == '.' && is_digit(t->cur[1])))
        return number(t);
    if (c == '"' || c == '\'')
        return string(t);
    return operator(t);
}
