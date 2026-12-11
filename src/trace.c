/* --trace: see trace.h. This file only draws; the tokenizer calls
 * trace_step() through its hook and does not know what is drawn.
 */
#include <stdlib.h>
#include <string.h>

#include "trace.h"

static void *xrealloc(void *p, size_t n)
{
    p = realloc(p, n);
    if (!p) {
        perror("minipy");
        exit(2);
    }
    return p;
}

void trace_begin(Trace *tr, FILE *out, const char *src, int len)
{
    memset(tr, 0, sizeof *tr);
    tr->out = out;
    tr->src = src;
    tr->src_len = len;
    for (int i = 0; i < len; i++)
        if (src[i] == '\n')
            tr->nlines++;
    tr->lines = xrealloc(NULL, sizeof *tr->lines * (size_t)(tr->nlines + 1));
    tr->line_lens = xrealloc(NULL, sizeof *tr->line_lens * (size_t)(tr->nlines + 1));
    const char *p = src;
    for (int n = 0; n < tr->nlines; n++) {
        const char *nl = memchr(p, '\n', (size_t)(src + len - p));
        tr->lines[n] = p;
        tr->line_lens[n] = (int)(nl - p);
        p = nl + 1;
    }
    fputs("{\"frames\": [\n", out);
}

void trace_end(Trace *tr)
{
    fputs("\n]}\n", tr->out);
    free(tr->lines);
    free(tr->line_lens);
    free(tr->tokens);
}

/* ---------------------------------------------------------------- JSON */

/* How many bytes of well-formed UTF-8 start at s (at most len), or 0. */
static int utf8_char_len(const unsigned char *s, int len)
{
    int n = s[0] < 0x80 ? 1 : s[0] >= 0xC2 && s[0] <= 0xDF ? 2
          : s[0] >= 0xE0 && s[0] <= 0xEF ? 3 : s[0] >= 0xF0 && s[0] <= 0xF4 ? 4 : 0;
    if (n == 0 || n > len)
        return 0;
    for (int i = 1; i < n; i++)
        if ((s[i] & 0xC0) != 0x80)
            return 0;
    if ((s[0] == 0xE0 && s[1] < 0xA0) || (s[0] == 0xED && s[1] >= 0xA0) ||   /* overlong, */
        (s[0] == 0xF0 && s[1] < 0x90) || (s[0] == 0xF4 && s[1] >= 0x90))     /* surrogate, */
        return 0;                                                            /* too large */
    return n;
}

/* A JSON string. Text that is not UTF-8, such as the bytes print() writes
   for a str with lone surrogates, is written a byte at a time as \udcXX,
   the escape Python's "surrogateescape" decoding gives those bytes, so
   that the file stays valid. */
void json_str(FILE *out, const char *s, int len)
{
    fputc('"', out);
    for (int i = 0; i < len; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c >= 0x80) {
            int n = utf8_char_len((const unsigned char *)s + i, len - i);
            if (n == 0) {
                fprintf(out, "\\udc%02x", c);
            } else {
                fwrite(s + i, 1, (size_t)n, out);
                i += n - 1;
            }
        } else if (c == '"' || c == '\\')
            fprintf(out, "\\%c", c);
        else if (c == '\n')
            fputs("\\n", out);
        else if (c == '\t')
            fputs("\\t", out);
        else if (c < 0x20)
            fprintf(out, "\\u%04x", c);
        else
            fputc(c, out);
    }
    fputc('"', out);
}

static void json_cstr(FILE *out, const char *s) { json_str(out, s, (int)strlen(s)); }

/* One board cell: {"t": text, "c": mark}. */
static void cell(FILE *out, bool *first, const char *text, int len, const char *mark)
{
    fputs(*first ? "" : ", ", out);
    *first = false;
    fputs("{\"t\": ", out);
    json_str(out, text, len);
    if (mark)
        fprintf(out, ", \"c\": \"%s\"", mark);
    fputc('}', out);
}

/* --------------------------------------------------------------- frame */

static bool line_has_comment(const Trace *tr, int line)
{
    return line <= tr->nlines && memchr(tr->lines[line - 1], '#', (size_t)tr->line_lens[line - 1]);
}

/* "8", "8 and 4", "12, 8 and 4": the levels popped, top first. */
static void popped_list(char *buf, size_t size, const Tokenizer *t, int old_depth)
{
    buf[0] = '\0';
    for (int i = old_depth; i > t->depth; i--) {
        size_t n = strlen(buf);
        const char *sep = i == old_depth ? "" : i == t->depth + 1 ? " and " : ", ";
        snprintf(buf + n, size - n, "%s%d", sep, t->indents[i]);
    }
}

static void caption(char *buf, size_t size, const Trace *tr, const Tokenizer *t, const Step *s)
{
    char where[64], popped[128];
    const Token *tok = &s->token;

    switch (s->kind) {
    case STEP_TOKEN:
        if (tok->type == TOK_INDENT)
            snprintf(buf, size, "INDENT, the one owed. Its text is the line's leading whitespace.");
        else if (tok->type == TOK_DEDENT && t->pending < 0)
            snprintf(buf, size, "DEDENT. %d more owed.", -t->pending);
        else if (tok->type == TOK_DEDENT)
            snprintf(buf, size, "DEDENT, the last one owed.");
        else if (tok->type == TOK_NEWLINE)
            snprintf(buf, size, "NEWLINE: the logical line ends here.");
        else if (tok->type == TOK_ENDMARKER)
            snprintf(buf, size, "ENDMARKER: the end of the input.");
        else if (tok->type == TOK_LPAR || tok->type == TOK_LSQB || tok->type == TOK_LBRACE)
            snprintf(buf, size, "%s '%.*s' opens a bracket. Until it closes, a newline does not end the line.",
                     token_name(tok->type), tok->len, tok->start);
        else if (tok->type == TOK_RPAR || tok->type == TOK_RSQB || tok->type == TOK_RBRACE)
            snprintf(buf, size, "%s '%.*s' closes the '%c' from line %d.", token_name(tok->type),
                     tok->len, tok->start, t->brackets[t->nesting], t->bracket_line[t->nesting]);
        else if (token_is_keyword(tok))
            snprintf(buf, size, "NAME '%.*s'. A keyword is still a NAME; the parser tells them apart.",
                     tok->len, tok->start);
        else
            snprintf(buf, size, "%s '%.*s'.", token_name(tok->type), tok->len, tok->start);
        break;
    case STEP_MEASURE:
        if (s->line > tr->nlines)
            snprintf(where, sizeof where, "End of input, which counts as column 0");
        else
            snprintf(where, sizeof where, "Line %d starts at column %d", s->line, s->col);
        popped_list(popped, sizeof popped, t, s->old_depth);
        if (t->depth > s->old_depth)
            snprintf(buf, size, "%s, deeper than the top of the stack (%d): push %d and owe one INDENT.",
                     where, t->indents[s->old_depth], s->col);
        else if (t->depth == s->old_depth)
            snprintf(buf, size, "%s, the same as the top of the stack: no INDENT or DEDENT.", where);
        else if (s->col == t->indents[t->depth])
            snprintf(buf, size, "%s: pop %s. The new top, %d, matches: %d DEDENT%s owed.", where,
                     popped, t->indents[t->depth], s->old_depth - t->depth,
                     s->old_depth - t->depth == 1 ? "" : "s");
        else
            snprintf(buf, size, "%s: pop %s. The new top is %d, and %d was never pushed.", where,
                     popped, t->indents[t->depth], s->col);
        break;
    case STEP_BLANK:
        snprintf(buf, size, "Line %d %s: no tokens, and its indentation is not measured.", s->line,
                 line_has_comment(tr, s->line) ? "holds only a comment" : "is blank");
        break;
    case STEP_JOIN:
        snprintf(buf, size, "A newline inside the '%c' from line %d: the logical line goes on. "
                 "No NEWLINE, and line %d's indentation is not measured.",
                 t->brackets[t->nesting - 1], t->bracket_line[t->nesting - 1], s->line + 1);
        break;
    case STEP_ERROR:
        snprintf(buf, size, "Stop with an error: %s.", t->error);
        break;
    }
}

void trace_step(void *ctx, const Tokenizer *t, const Step *s)
{
    Trace *tr = ctx;
    FILE *out = tr->out;
    bool first;
    char cap[512];
    int from = -1, to = -1;     /* the columns under the caret, [from, to) */

    if (s->kind == STEP_TOKEN) {
        if (tr->ntokens == tr->cap) {
            tr->cap = tr->cap ? 2 * tr->cap : 64;
            tr->tokens = xrealloc(tr->tokens, sizeof *tr->tokens * (size_t)tr->cap);
        }
        tr->tokens[tr->ntokens++] = s->token;
        from = s->token.col;
        to = s->token.end_col > from ? s->token.end_col : from + 1;
    } else if (s->kind != STEP_BLANK) {
        from = s->col;
        to = from + 1;
    }
    caption(cap, sizeof cap, tr, t, s);

    fputs(tr->frames++ ? ",\n" : "", out);
    fputs("{\"caption\": ", out);
    json_cstr(out, cap);
    fputs(", \"blocks\": [\n", out);

    /* The source, with the current line marked and a caret row under it. */
    fputs("  {\"label\": \"source\", \"table\": {\"cols\": [\"line\", \"text\"], \"rows\": [", out);
    for (int n = 1; n <= tr->nlines + 1; n++) {
        bool on = n == s->line;
        if (n > tr->nlines && !on)
            break;
        fputs(n > 1 ? ", " : "", out);
        fprintf(out, "{\"v\": [%d, ", n);
        if (n <= tr->nlines)
            json_str(out, tr->lines[n - 1], tr->line_lens[n - 1]);
        else
            json_cstr(out, "(end of input)");
        fputs(on ? "], \"c\": \"on\"}" : "]}", out);
        if (on && from >= 0) {
            char caret[256];
            int k = 0;
            for (; k < from && k < 200; k++)
                caret[k] = ' ';
            for (; k < to && k < 200; k++)
                caret[k] = '^';
            fputs(", {\"v\": [\"\", ", out);
            json_str(out, caret, k);
            fputs("]}", out);
        }
    }
    fputs("]}},\n", out);

    /* The indentation stack, bottom first. */
    fputs("  {\"label\": \"indentation stack\", \"row\": [", out);
    first = true;
    int shown = s->kind == STEP_MEASURE && s->old_depth > t->depth ? s->old_depth : t->depth;
    for (int i = 0; i <= shown; i++) {
        char num[16];
        int n = snprintf(num, sizeof num, "%d", t->indents[i]);
        const char *mark = NULL;
        if (i > t->depth)
            mark = "gone";      /* popped by this step; the array keeps the value */
        else if (s->kind == STEP_MEASURE && i == t->depth && t->depth > s->old_depth)
            mark = "new";
        cell(out, &first, num, n, mark);
    }
    fputs("]},\n", out);

    /* Open brackets, innermost last. */
    bool closing = s->kind == STEP_TOKEN && (s->token.type == TOK_RPAR || s->token.type == TOK_RSQB ||
                                             s->token.type == TOK_RBRACE);
    bool opening = s->kind == STEP_TOKEN && (s->token.type == TOK_LPAR || s->token.type == TOK_LSQB ||
                                             s->token.type == TOK_LBRACE);
    int nb = t->nesting + (closing ? 1 : 0);
    if (nb == 0) {
        fputs("  {\"label\": \"open brackets: none\"},\n", out);
    } else {
        fputs("  {\"label\": \"open brackets\", \"row\": [", out);
        first = true;
        for (int i = 0; i < nb; i++) {
            const char *mark = closing && i == nb - 1 ? "gone" : opening && i == nb - 1 ? "new" : NULL;
            cell(out, &first, &t->brackets[i], 1, mark);
        }
        fputs("]},\n", out);
    }

    /* The tokens so far, the newest marked. */
    if (tr->ntokens == 0) {
        fputs("  {\"label\": \"tokens: none yet\"}", out);
    } else {
        fputs("  {\"label\": \"tokens\", \"row\": [", out);
        first = true;
        for (int i = 0; i < tr->ntokens; i++) {
            const Token *tok = &tr->tokens[i];
            char text[96];
            int n;
            if (tok->type == TOK_NAME || tok->type == TOK_NUMBER || tok->type == TOK_STRING ||
                token_text(tok->type))
                n = snprintf(text, sizeof text, "%s %.*s", token_name(tok->type),
                             tok->len > 60 ? 60 : tok->len, tok->start);
            else
                n = snprintf(text, sizeof text, "%s", token_name(tok->type));
            bool newest = s->kind == STEP_TOKEN && i == tr->ntokens - 1;
            cell(out, &first, text, n, newest ? "new" : NULL);
        }
        fputs("]}", out);
    }
    fputs("\n]}", out);
}
