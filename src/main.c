/* minipy: a small Python, written in C one piece at a time.
 *
 * Lesson 1 has only the tokenizer:
 *   minipy --tokens file.py   one token per line, in the format of
 *                             `python3 -m tokenize -e`
 *   minipy --trace file.py    the tokenizer's steps as JSON
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tokenizer.h"
#include "trace.h"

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
    fputs("usage: minipy --tokens FILE.py\n"
          "       minipy --trace FILE.py\n"
          "This is minipy at lesson 1: it only tokenizes.\n", stderr);
    return 2;
}

int main(int argc, char **argv)
{
    if (argc != 3)
        return usage();
    bool tokens = strcmp(argv[1], "--tokens") == 0;
    bool trace = strcmp(argv[1], "--trace") == 0;
    if (!tokens && !trace)
        return usage();

    const char *path = argv[2];
    int len;
    bool implicit_newline;
    char *src = read_source(path, &len, &implicit_newline);
    if (!src)
        return 1;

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
        if (tokens)
            print_token(&tok);
        if (tok.type == TOK_ENDMARKER)
            break;
    }

    if (trace)
        trace_end(&tr);
    fflush(stdout);
    if (t.error)
        fprintf(stderr, "%s:%d:%d: error: %s\n", path, t.error_line, t.error_col + 1, t.error);
    free(src);
    return t.error ? 1 : 0;
}
