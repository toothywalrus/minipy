/* The parser. See parser.h for the interface.
 *
 * The functions are named after the rules of CPython's Grammar/python.gram
 * that they stand for, so the two can be read side by side. The grammar
 * has one rule per level of operator precedence; minipy has one function,
 * binary(), for all the binary and unary arithmetic operators.
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "literal.h"
#include "parser.h"

void parser_init(Parser *p, Tokenizer *t, Arena *arena)
{
    memset(p, 0, sizeof *p);
    p->t = t;
    p->arena = arena;
}

/* -------------------------------------------------------------- tokens */

static void step(Parser *p, PStep s)
{
    if (p->hook)
        p->hook(p->hook_ctx, p, &s);
}

/* For --decisions and --trace-decide: the parser chose one way on, having
   looked at the current token, and at the next one too if peeked. minipy
   never goes back on a choice. */
static void decide_peeked(Parser *p, const char *rule, const char *choice, bool peeked)
{
    step(p, (PStep){ .kind = PSTEP_DECIDE, .rule = rule, .choice = choice, .peeked = peeked });
}

static void decide(Parser *p, const char *rule, const char *choice)
{
    decide_peeked(p, rule, choice, false);
}

#if defined(__GNUC__)
#define PRINTF_LIKE(fmt, args) __attribute__((format(printf, fmt, args)))
#else
#define PRINTF_LIKE(fmt, args)
#endif

/* Record the first error at a 0-based column; always returns NULL. */
PRINTF_LIKE(4, 5)
static void *error_at(Parser *p, int line, int col, const char *fmt, ...)
{
    if (p->error)
        return NULL;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(p->error_buf, sizeof p->error_buf, fmt, ap);
    va_end(ap);
    p->error = p->error_buf;
    p->error_line = line;
    p->error_col = col;
    step(p, (PStep){ .kind = PSTEP_ERROR });
    return NULL;
}

/* The length of a source line, without its newline. */
static int line_length(const Parser *p, int line)
{
    const char *s = p->t->src, *end = p->t->end;
    for (int i = 1; i < line && s < end; s++)
        if (*s == '\n')
            i++;
    const char *e = s;
    while (e < end && *e != '\n')
        e++;
    return (int)(e - s);
}

/* A token from the tokenizer. If it is an error, the tokenizer's error
   becomes the parser's, except for a stray character such as $, which
   CPython's tokenizer passes on and its parser rejects as invalid syntax. */
static Token read_token(Parser *p)
{
    Token tok = next_token(p->t);
    p->last = tok;
    p->tokens_read++;
    if (tok.type == TOK_ERRORTOKEN && !p->error) {
        if (p->t->error_kind == TOKERR_CHAR)
            error_at(p, p->t->error_line, p->t->error_col, "invalid syntax");
        else if (p->t->error_kind == TOKERR_DEDENT)     /* at the end of the line, */
            error_at(p, p->t->error_line,               /* as CPython's parser does */
                     line_length(p, p->t->error_line), "%s", p->t->error);
        else
            error_at(p, p->t->error_line, p->t->error_col, "%s", p->t->error);
    }
    return tok;
}

/* Consume the current token and move to the next. */
static Token advance(Parser *p)
{
    Token old = p->tok;
    if (old.type != TOK_NEWLINE && old.type != TOK_INDENT && old.type != TOK_DEDENT) {
        p->end_line = old.end_line;     /* as CPython, where a node ends */
        p->end_col = old.end_col;       /* (pegen.c, _PyPegen_get_last_nonnwhitespace_token) */
    }
    if (p->has_ahead) {
        p->tok = p->ahead;
        p->has_ahead = false;
    } else if (old.type != TOK_ENDMARKER && old.type != TOK_ERRORTOKEN) {
        p->tok = read_token(p);
    }
    return old;
}

/* The token after the current one, without consuming anything. */
static const Token *peek(Parser *p)
{
    if (!p->has_ahead) {
        p->ahead = read_token(p);
        p->has_ahead = true;
    }
    return &p->ahead;
}

static bool is_text(const Token *tok, const char *s)
{
    return (int)strlen(s) == tok->len && memcmp(tok->start, s, (size_t)tok->len) == 0;
}

static bool at(const Parser *p, TokenType type) { return p->tok.type == type; }

/* The current token is the keyword kw. */
static bool at_keyword(const Parser *p, const char *kw)
{
    return p->tok.type == TOK_NAME && is_text(&p->tok, kw);
}

static bool accept(Parser *p, TokenType type)
{
    if (!at(p, type))
        return false;
    advance(p);
    return true;
}

/* The 0-based column at which CPython reports an error at token t. INDENT,
   DEDENT and ENDMARKER have no column in CPython's parser; an error there
   is placed where its tokenizer stopped (pegen_errors.c,
   _PyPegen_raise_error): after the indentation, or at the end of the
   input, after the last line. */
static void token_location(const Parser *p, const Token *t, int *line, int *col)
{
    *line = t->line;
    *col = t->col;
    bool at_end = t->start >= p->t->end;
    if ((t->type == TOK_ENDMARKER || (t->type == TOK_DEDENT && at_end)) && t->line > 1) {
        *line = t->line - 1;
        *col = line_length(p, *line);
    } else if (t->type == TOK_INDENT || t->type == TOK_DEDENT) {
        *col = t->end_col - 1;
    }
}

/* Where CPython reports a syntax error it has no better message for: at
   the furthest token the parser has read (pegen.c, _PyPegen_run_parser),
   which for minipy is the current token or the one peek() read after it.
   An INDENT there is an "unexpected indent", at the end of the indentation. */
static void *syntax_error(Parser *p)
{
    if (p->error)
        return NULL;
    int line, col;
    token_location(p, &p->last, &line, &col);
    if (p->last.type == TOK_INDENT)
        return error_at(p, line, col, "unexpected indent");
    return error_at(p, line, col, "invalid syntax");
}

static void *unsupported(Parser *p, const Token *t, const char *what)
{
    return error_at(p, t->line, t->col, "%s not supported", what);
}

static bool expect(Parser *p, TokenType type)
{
    if (accept(p, type))
        return true;
    syntax_error(p);
    return false;
}

/* ----------------------------------------------------------- building */

static Expr *new_expr(Parser *p, ExprKind kind, Token start)
{
    Expr *e = arena_alloc(p->arena, sizeof *e);
    e->kind = kind;
    e->pos = (Pos){ start.line, start.col, p->end_line, p->end_col };
    return e;
}

/* A list being built: a malloc'ed array that grows, copied into the arena
   when it is complete. */
typedef struct { void **items; int n, cap; } Vec;

static void vec_push(Vec *v, void *x)
{
    if (v->n == v->cap) {
        v->cap = v->cap ? 2 * v->cap : 4;
        v->items = realloc(v->items, sizeof *v->items * (size_t)v->cap);
        if (!v->items) {
            perror("minipy");
            exit(2);
        }
    }
    v->items[v->n++] = x;
}

static ExprList vec_exprs(Parser *p, Vec *v)
{
    ExprList l = { v->n, NULL };
    if (v->n) {
        l.items = arena_alloc(p->arena, sizeof *l.items * (size_t)v->n);
        memcpy(l.items, v->items, sizeof *l.items * (size_t)v->n);
    }
    free(v->items);
    *v = (Vec){ 0 };
    return l;
}

/* ------------------------------------------------------- expressions */

static Expr *expression(Parser *p);
static Expr *binary(Parser *p, int min_prec);

/* Tokens that can begin an expression; used to tell a trailing comma,
   as in (1, 2,), from one followed by another element. */
static bool starts_expression(const Parser *p)
{
    switch (p->tok.type) {
    case TOK_NUMBER: case TOK_STRING: case TOK_LPAR: case TOK_LSQB:
    case TOK_LBRACE: case TOK_MINUS: case TOK_PLUS: case TOK_TILDE:
    case TOK_ELLIPSIS: case TOK_STAR:
        return true;
    case TOK_NAME:
        return !token_is_keyword(&p->tok) || at_keyword(p, "not") ||
               at_keyword(p, "True") || at_keyword(p, "False") || at_keyword(p, "None") ||
               at_keyword(p, "lambda") || at_keyword(p, "await");
    default:
        return false;
    }
}

/* Constructs minipy does not parse yet get an error of their own rather
   than "invalid syntax". */
static bool reject_unsupported(Parser *p)
{
    if (at_keyword(p, "lambda"))
        return unsupported(p, &p->tok, "lambda is"), true;
    if (at_keyword(p, "await"))
        return unsupported(p, &p->tok, "await is"), true;
    if (at_keyword(p, "yield"))
        return unsupported(p, &p->tok, "yield is"), true;
    if (at(p, TOK_STAR) || at(p, TOK_DOUBLESTAR))
        return unsupported(p, &p->tok, "unpacking with * and ** is"), true;
    return false;
}

static bool reject_comprehension(Parser *p)
{
    if (at_keyword(p, "for") || at_keyword(p, "async")) {
        unsupported(p, &p->tok, "comprehensions are");
        return true;
    }
    if (at(p, TOK_COLONEQUAL)) {
        unsupported(p, &p->tok, "':=' is");
        return true;
    }
    return false;
}

/* Elements separated by commas up to the closing token, an optional
   trailing comma allowed. *had_comma says whether there was any comma. */
static bool comma_list(Parser *p, Vec *v, TokenType close, bool *had_comma)
{
    *had_comma = false;
    while (!at(p, close)) {
        if (reject_unsupported(p))
            return false;
        Expr *e = expression(p);
        if (!e || reject_comprehension(p))
            return false;
        vec_push(v, e);
        if (!accept(p, TOK_COMMA))
            break;
        *had_comma = true;
    }
    return true;
}

/* One or more adjacent string literals, which Python joins into one. */
static Expr *strings(Parser *p)
{
    Token start = p->tok;
    int total = 0;
    char *value = NULL;
    while (at(p, TOK_STRING)) {
        char *part;
        int len;
        const char *err = decode_string(p->arena, p->tok.start, p->tok.len, &part, &len);
        if (err)
            return error_at(p, p->tok.line, p->tok.col, "%s", err);
        char *joined = arena_alloc(p->arena, (size_t)(total + len) + 1);
        if (total)
            memcpy(joined, value, (size_t)total);
        memcpy(joined + total, part, (size_t)len);
        value = joined;
        total += len;
        advance(p);
    }
    Expr *e = new_expr(p, Constant_kind, start);
    e->v.Constant.kind = CONST_STR;
    e->v.Constant.s = value ? value : "";
    e->v.Constant.len = total;
    return e;
}

static Expr *number(Parser *p)
{
    Token t = advance(p);
    Expr *e = new_expr(p, Constant_kind, t);
    e->v.Constant.s = t.start;
    e->v.Constant.len = t.len;
    if (memchr(t.start, '.', (size_t)t.len) || memchr(t.start, 'e', (size_t)t.len) ||
        memchr(t.start, 'E', (size_t)t.len)) {
        char buf[400];
        int n = t.len < (int)sizeof buf - 1 ? t.len : (int)sizeof buf - 1;
        memcpy(buf, t.start, (size_t)n);
        buf[n] = '\0';
        e->v.Constant.kind = CONST_FLOAT;
        e->v.Constant.f = strtod(buf, NULL);    /* 1e999 is inf, as in Python */
    } else {
        e->v.Constant.kind = CONST_INT;
    }
    return e;
}

/* ( ... ): a parenthesized expression, which is just that expression, or a
   tuple, which includes the parentheses in its position. */
static Expr *group_or_tuple(Parser *p)
{
    Token start = advance(p);
    if (at_keyword(p, "yield"))
        return unsupported(p, &p->tok, "yield is");
    Vec v = { 0 };
    bool had_comma;
    if (!comma_list(p, &v, TOK_RPAR, &had_comma) || !expect(p, TOK_RPAR)) {
        free(v.items);
        return NULL;
    }
    if (v.n == 1 && !had_comma) {
        Expr *e = v.items[0];
        free(v.items);
        return e;
    }
    Expr *e = new_expr(p, Tuple_kind, start);
    e->v.Tuple.elts = vec_exprs(p, &v);
    return e;
}

static Expr *list_display(Parser *p)
{
    Token start = advance(p);
    Vec v = { 0 };
    bool had_comma;
    if (!comma_list(p, &v, TOK_RSQB, &had_comma) || !expect(p, TOK_RSQB)) {
        free(v.items);
        return NULL;
    }
    Expr *e = new_expr(p, List_kind, start);
    e->v.List.elts = vec_exprs(p, &v);
    return e;
}

/* { ... }: a dict if the first element has a colon, otherwise a set. */
static Expr *brace_display(Parser *p)
{
    Token start = advance(p);
    Vec keys = { 0 }, values = { 0 };
    bool is_dict = at(p, TOK_RBRACE);
    while (!at(p, TOK_RBRACE)) {
        if (reject_unsupported(p))
            goto fail;
        Expr *k = expression(p);
        if (!k || reject_comprehension(p))
            goto fail;
        if (keys.n == 0)
            is_dict = at(p, TOK_COLON);
        vec_push(&keys, k);
        if (is_dict) {
            if (!expect(p, TOK_COLON))
                goto fail;
            if (reject_unsupported(p))
                goto fail;
            Expr *val = expression(p);
            if (!val || reject_comprehension(p))
                goto fail;
            vec_push(&values, val);
        }
        if (!accept(p, TOK_COMMA))
            break;
    }
    if (!expect(p, TOK_RBRACE))
        goto fail;
    Expr *e = new_expr(p, is_dict ? Dict_kind : Set_kind, start);
    if (is_dict) {
        e->v.Dict.keys = vec_exprs(p, &keys);
        e->v.Dict.values = vec_exprs(p, &values);
    } else {
        e->v.Set.elts = vec_exprs(p, &keys);
    }
    return e;
fail:
    free(keys.items);
    free(values.items);
    return NULL;
}

/* atom: NAME | True | False | None | strings | NUMBER | (...) | [...] |
         {...} | ... */
static Expr *atom(Parser *p)
{
    Token t = p->tok;
    switch (t.type) {
    case TOK_NAME:
        if (reject_unsupported(p))
            return NULL;
        if (at_keyword(p, "True") || at_keyword(p, "False") || at_keyword(p, "None")) {
            decide(p, "atom", "a Constant");
            advance(p);
            Expr *e = new_expr(p, Constant_kind, t);
            e->v.Constant.kind = is_text(&t, "True") ? CONST_TRUE
                               : is_text(&t, "False") ? CONST_FALSE : CONST_NONE;
            return e;
        }
        if (token_is_keyword(&t))
            return syntax_error(p);
        decide(p, "atom", "a Name");
        advance(p);
        Expr *e = new_expr(p, Name_kind, t);
        e->v.Name.id = arena_strndup(p->arena, t.start, (size_t)t.len);
        e->v.Name.ix = 0;
        return e;
    case TOK_NUMBER:
        decide(p, "atom", "a Constant");
        return number(p);
    case TOK_STRING:
        decide(p, "atom", "a Constant: one or more strings");
        return strings(p);
    case TOK_LPAR:
        decide(p, "atom", "a parenthesized expression or a tuple");
        return group_or_tuple(p);
    case TOK_LSQB:
        decide(p, "atom", "a List");
        return list_display(p);
    case TOK_LBRACE:
        decide(p, "atom", "a Dict or a Set");
        return brace_display(p);
    case TOK_ELLIPSIS: {
        advance(p);
        Expr *e = new_expr(p, Constant_kind, t);
        e->v.Constant.kind = CONST_ELLIPSIS;
        return e;
    }
    default:
        if (reject_unsupported(p))
            return NULL;
        return syntax_error(p);
    }
}

/* Call arguments: positional ones, then keyword ones (NAME=expression).
   Telling `f(x=1)` from `f(x)` takes two tokens: a NAME, then '='. */
static bool arguments(Parser *p, Expr *call)
{
    Vec args = { 0 }, kws = { 0 };
    bool positional_after_keyword = false;
    while (!at(p, TOK_RPAR)) {
        if (reject_unsupported(p))
            goto fail;
        bool name = at(p, TOK_NAME) && !token_is_keyword(&p->tok);
        bool keyword = name && peek(p)->type == TOK_EQUAL;
        decide_peeked(p, "arguments", keyword ? "a keyword argument" : "a positional argument",
                      name);
        if (keyword) {
            Token name = advance(p);
            advance(p);                 /* the '=' */
            Expr *value = expression(p);
            if (!value)
                goto fail;
            Keyword *k = arena_alloc(p->arena, sizeof *k);
            k->arg = arena_strndup(p->arena, name.start, (size_t)name.len);
            k->value = value;
            k->pos = (Pos){ name.line, name.col, p->end_line, p->end_col };
            vec_push(&kws, k);
        } else {
            Expr *e = expression(p);
            if (!e || reject_comprehension(p))
                goto fail;
            positional_after_keyword |= kws.n > 0;
            vec_push(&args, e);
        }
        if (!accept(p, TOK_COMMA))
            break;
    }
    /* CPython finds this in its second pass, after reading the whole
       argument list, and reports it where the list ends. */
    if (positional_after_keyword && at(p, TOK_RPAR)) {
        error_at(p, p->tok.line, p->tok.col, "positional argument follows keyword argument");
        goto fail;
    }
    if (!expect(p, TOK_RPAR))
        goto fail;
    call->v.Call.args = vec_exprs(p, &args);
    call->v.Call.keywords.n = kws.n;
    if (kws.n) {
        call->v.Call.keywords.items = arena_alloc(p->arena, sizeof(Keyword *) * (size_t)kws.n);
        memcpy(call->v.Call.keywords.items, kws.items, sizeof(Keyword *) * (size_t)kws.n);
    }
    free(kws.items);
    return true;
fail:
    free(args.items);
    free(kws.items);
    return false;
}

/* slice: [expression] ':' [expression] [':' [expression]] | expression */
static Expr *slice(Parser *p)
{
    Token start = p->tok;
    Expr *lower = NULL, *upper = NULL, *step_ = NULL;
    if (!at(p, TOK_COLON)) {
        if (reject_unsupported(p))
            return NULL;
        lower = expression(p);
        if (!lower || reject_comprehension(p))
            return NULL;
        if (!at(p, TOK_COLON))
            return lower;
    }
    advance(p);                         /* the first ':' */
    if (!at(p, TOK_COLON) && !at(p, TOK_COMMA) && !at(p, TOK_RSQB) &&
        !(upper = expression(p)))
        return NULL;
    if (accept(p, TOK_COLON) && !at(p, TOK_COMMA) && !at(p, TOK_RSQB) &&
        !(step_ = expression(p)))
        return NULL;
    Expr *e = new_expr(p, Slice_kind, start);
    e->v.Slice.lower = lower;
    e->v.Slice.upper = upper;
    e->v.Slice.step = step_;
    return e;
}

/* slices: one slice, or several separated by commas, which make a tuple. */
static Expr *slices(Parser *p)
{
    Token start = p->tok;
    Vec v = { 0 };
    bool had_comma = false;
    while (!at(p, TOK_RSQB)) {
        Expr *e = slice(p);
        if (!e) {
            free(v.items);
            return NULL;
        }
        vec_push(&v, e);
        if (!accept(p, TOK_COMMA))
            break;
        had_comma = true;
    }
    if (v.n == 0) {
        free(v.items);
        return syntax_error(p);         /* a[] */
    }
    if (v.n == 1 && !had_comma) {
        Expr *e = v.items[0];
        free(v.items);
        return e;
    }
    Expr *e = new_expr(p, Tuple_kind, start);
    e->v.Tuple.elts = vec_exprs(p, &v);
    return e;
}

/* primary: an atom followed by any number of .name, (args) and [index]. */
static Expr *primary(Parser *p)
{
    Token start = p->tok;
    Expr *e = atom(p);
    while (e) {
        decide(p, "primary", at(p, TOK_DOT) ? "an Attribute" : at(p, TOK_LPAR) ? "a Call"
                           : at(p, TOK_LSQB) ? "a Subscript" : "nothing more: return");
        if (accept(p, TOK_DOT)) {
            if (!at(p, TOK_NAME) || token_is_keyword(&p->tok))
                return syntax_error(p);
            Token name = advance(p);
            Expr *a = new_expr(p, Attribute_kind, start);
            a->v.Attribute.value = e;
            a->v.Attribute.attr = arena_strndup(p->arena, name.start, (size_t)name.len);
            e = a;
        } else if (accept(p, TOK_LPAR)) {
            Expr *c = new_expr(p, Call_kind, start);
            c->v.Call.func = e;
            if (!arguments(p, c))
                return NULL;
            c->pos = (Pos){ start.line, start.col, p->end_line, p->end_col };
            e = c;
        } else if (accept(p, TOK_LSQB)) {
            Expr *index = slices(p);
            if (!index || !expect(p, TOK_RSQB))
                return NULL;
            Expr *s = new_expr(p, Subscript_kind, start);
            s->v.Subscript.value = e;
            s->v.Subscript.slice = index;
            e = s;
        } else {
            break;
        }
    }
    return e;
}

/* The binary operators, by token. Their precedences, loosest first, follow
   the chain of rules in CPython's grammar: bitwise_or, bitwise_xor,
   bitwise_and, shift_expr, sum, term, factor (the unary operators), power. */
static const struct { TokenType tok; Operator op; int prec; } binary_ops[] = {
    { TOK_VBAR, BitOr, PREC_BITOR },        { TOK_CIRCUMFLEX, BitXor, PREC_BITXOR },
    { TOK_AMPER, BitAnd, PREC_BITAND },     { TOK_LEFTSHIFT, LShift, PREC_SHIFT },
    { TOK_RIGHTSHIFT, RShift, PREC_SHIFT }, { TOK_PLUS, Add, PREC_SUM },
    { TOK_MINUS, Sub, PREC_SUM },           { TOK_STAR, Mult, PREC_TERM },
    { TOK_SLASH, Div, PREC_TERM },          { TOK_DOUBLESLASH, FloorDiv, PREC_TERM },
    { TOK_PERCENT, Mod, PREC_TERM },        { TOK_AT, MatMult, PREC_TERM },
    { TOK_DOUBLESTAR, Pow, PREC_POWER },
};

static int binary_op(TokenType type, Operator *op)
{
    for (size_t i = 0; i < sizeof binary_ops / sizeof binary_ops[0]; i++)
        if (binary_ops[i].tok == type) {
            *op = binary_ops[i].op;
            return binary_ops[i].prec;
        }
    return 0;
}

/* Precedence climbing. Parse an operand, then keep taking operators that
   bind at least as tightly as min_prec; each one's right side is parsed by
   a recursive call that only takes operators binding tighter still (or as
   tightly, for the right-associative **). A unary -, + or ~ binds looser
   than ** and tighter than everything else: -x**2 is -(x**2). */
static Expr *binary(Parser *p, int min_prec)
{
    if (++p->depth > MAX_PARSE_DEPTH)
        return error_at(p, p->tok.line, p->tok.col, "expression too deeply nested");
    step(p, (PStep){ .kind = PSTEP_ENTER, .min_prec = min_prec });
    Token start = p->tok;
    Expr *left;
    if (at(p, TOK_MINUS) || at(p, TOK_PLUS) || at(p, TOK_TILDE)) {
        Token op = advance(p);
        Expr *operand = binary(p, PREC_UNARY);
        if (!operand)
            return NULL;
        left = new_expr(p, UnaryOp_kind, start);
        left->v.UnaryOp.op = op.type == TOK_MINUS ? USub : op.type == TOK_PLUS ? UAdd : Invert;
        left->v.UnaryOp.operand = operand;
        step(p, (PStep){ .kind = PSTEP_BUILD, .node = left });
    } else {
        left = primary(p);
        if (!left)
            return NULL;
        step(p, (PStep){ .kind = PSTEP_OPERAND, .node = left });
    }
    for (;;) {
        Operator op;
        int prec = binary_op(p->tok.type, &op);
        step(p, (PStep){ .kind = PSTEP_LOOK, .min_prec = min_prec, .prec = prec });
        if (prec == 0 || prec < min_prec)
            break;
        advance(p);
        Expr *right = binary(p, op == Pow ? prec : prec + 1);
        if (!right)
            return NULL;
        Expr *e = new_expr(p, BinOp_kind, start);
        e->v.BinOp.left = left;
        e->v.BinOp.op = op;
        e->v.BinOp.right = right;
        left = e;
        step(p, (PStep){ .kind = PSTEP_BUILD, .node = left });
    }
    p->depth--;
    step(p, (PStep){ .kind = PSTEP_RETURN, .min_prec = min_prec, .node = left });
    return left;
}

/* A comparison operator at the current token, which takes two tokens for
   `not in` and `is not`; returns how many, or 0 if there is none. */
static int comparison_op(Parser *p, CmpOperator *op)
{
    switch (p->tok.type) {
    case TOK_EQEQUAL: *op = Eq; return 1;
    case TOK_NOTEQUAL: *op = NotEq; return 1;
    case TOK_LESS: *op = Lt; return 1;
    case TOK_LESSEQUAL: *op = LtE; return 1;
    case TOK_GREATER: *op = Gt; return 1;
    case TOK_GREATEREQUAL: *op = GtE; return 1;
    default: break;
    }
    if (at_keyword(p, "in")) {
        *op = In;
        return 1;
    }
    if (at_keyword(p, "is")) {
        const Token *next = peek(p);
        bool is_not = next->type == TOK_NAME && is_text(next, "not");
        *op = is_not ? IsNot : Is;
        return is_not ? 2 : 1;
    }
    if (at_keyword(p, "not")) {
        const Token *next = peek(p);
        if (next->type == TOK_NAME && is_text(next, "in")) {
            *op = NotIn;
            return 2;
        }
    }
    return 0;
}

/* comparison: a chain like a < b <= c is one Compare node, with a list
   of operators and a list of the operands after the first. */
static Expr *comparison(Parser *p)
{
    Token start = p->tok;
    Expr *left = binary(p, PREC_BITOR);
    CmpOperator op;
    int n;
    if (!left || !(n = comparison_op(p, &op)))
        return left;
    Vec ops = { 0 }, rights = { 0 };
    do {
        while (n--)
            advance(p);
        Expr *right = binary(p, PREC_BITOR);
        if (!right) {
            free(ops.items);
            free(rights.items);
            return NULL;
        }
        CmpOperator *o = arena_alloc(p->arena, sizeof *o);
        *o = op;
        vec_push(&ops, o);
        vec_push(&rights, right);
    } while ((n = comparison_op(p, &op)));
    Expr *e = new_expr(p, Compare_kind, start);
    e->v.Compare.left = left;
    e->v.Compare.ops.n = ops.n;
    e->v.Compare.ops.items = arena_alloc(p->arena, sizeof(CmpOperator) * (size_t)ops.n);
    for (int i = 0; i < ops.n; i++)
        e->v.Compare.ops.items[i] = *(CmpOperator *)ops.items[i];
    free(ops.items);
    e->v.Compare.comparators = vec_exprs(p, &rights);
    return e;
}

/* inversion: 'not' inversion | comparison */
static Expr *inversion(Parser *p)
{
    if (!at_keyword(p, "not"))
        return comparison(p);
    if (++p->depth > MAX_PARSE_DEPTH)
        return error_at(p, p->tok.line, p->tok.col, "expression too deeply nested");
    Token start = advance(p);
    Expr *operand = inversion(p);
    if (!operand)
        return NULL;
    p->depth--;
    Expr *e = new_expr(p, UnaryOp_kind, start);
    e->v.UnaryOp.op = Not;
    e->v.UnaryOp.operand = operand;
    return e;
}

/* conjunction and disjunction: a and b and c is one BoolOp with three
   values, built in the loop; (a and b) and c is two. */
static Expr *bool_chain(Parser *p, const char *kw, BoolOperator op,
                        Expr *(*operand)(Parser *))
{
    Token start = p->tok;
    Expr *first = operand(p);
    if (!first || !at_keyword(p, kw))
        return first;
    Vec v = { 0 };
    vec_push(&v, first);
    while (at_keyword(p, kw)) {
        advance(p);
        Expr *e = operand(p);
        if (!e) {
            free(v.items);
            return NULL;
        }
        vec_push(&v, e);
    }
    Expr *e = new_expr(p, BoolOp_kind, start);
    e->v.BoolOp.op = op;
    e->v.BoolOp.values = vec_exprs(p, &v);
    return e;
}

static Expr *conjunction(Parser *p) { return bool_chain(p, "and", And, inversion); }
static Expr *disjunction(Parser *p) { return bool_chain(p, "or", Or, conjunction); }

/* expression: disjunction ['if' disjunction 'else' expression] */
static Expr *expression(Parser *p)
{
    if (reject_unsupported(p))
        return NULL;
    if (++p->depth > MAX_PARSE_DEPTH)
        return error_at(p, p->tok.line, p->tok.col, "expression too deeply nested");
    Token start = p->tok;
    Expr *body = disjunction(p);
    if (body && at_keyword(p, "if")) {
        advance(p);
        Expr *test = disjunction(p);
        if (!test)
            return NULL;
        if (!at_keyword(p, "else"))
            return error_at(p, start.line, start.col, "expected 'else' after 'if' expression");
        advance(p);
        Expr *orelse = expression(p);
        if (!orelse)
            return NULL;
        Expr *e = new_expr(p, IfExp_kind, start);
        e->v.IfExp.test = test;
        e->v.IfExp.body = body;
        e->v.IfExp.orelse = orelse;
        body = e;
    }
    p->depth--;
    return body;
}

/* star_expressions, without the stars: a, b is a tuple without
   parentheses. */
static Expr *star_expressions(Parser *p)
{
    Token start = p->tok;
    Expr *first = expression(p);
    if (!first || !at(p, TOK_COMMA))
        return first;
    Vec v = { 0 };
    vec_push(&v, first);
    while (accept(p, TOK_COMMA) && starts_expression(p)) {
        Expr *e = expression(p);
        if (!e) {
            free(v.items);
            return NULL;
        }
        vec_push(&v, e);
    }
    Expr *e = new_expr(p, Tuple_kind, start);
    e->v.Tuple.elts = vec_exprs(p, &v);
    return e;
}

/* -------------------------------------------------------- statements */

/* For --trace-stmt: a statement function starts or ends, a statement is
   built. */
static void rule(Parser *p, const char *name)
{
    step(p, (PStep){ .kind = PSTEP_RULE, .rule = name });
}

static void rule_end(Parser *p, const char *name)
{
    step(p, (PStep){ .kind = PSTEP_RULE_END, .rule = name });
}

static Stmt *built(Parser *p, Stmt *s)
{
    step(p, (PStep){ .kind = PSTEP_STMT, .stmt = s });
    return s;
}

/* Consume a NEWLINE, INDENT or DEDENT (the trace sees it first). */
static void layout(Parser *p)
{
    step(p, (PStep){ .kind = PSTEP_LAYOUT, .token = p->tok });
    advance(p);
}

/* A statement from start to the end of the last token consumed. */
static Stmt *new_stmt(Parser *p, StmtKind kind, Token start)
{
    Stmt *s = arena_alloc(p->arena, sizeof *s);
    s->kind = kind;
    s->pos = (Pos){ start.line, start.col, p->end_line, p->end_col };
    return s;
}

static StmtList vec_stmts(Parser *p, Vec *v)
{
    StmtList l = { v->n, NULL };
    if (v->n) {
        l.items = arena_alloc(p->arena, sizeof *l.items * (size_t)v->n);
        memcpy(l.items, v->items, sizeof *l.items * (size_t)v->n);
    }
    free(v->items);
    *v = (Vec){ 0 };
    return l;
}

/* An error at token t, placed as CPython places it. */
PRINTF_LIKE(3, 4)
static void *error_at_token(Parser *p, const Token *t, const char *fmt, ...)
{
    char msg[160];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    int line, col;
    token_location(p, t, &line, &col);
    return error_at(p, line, col, "%s", msg);
}

/* A token the grammar insists on, like the ':' after else: if it is not
   there, "expected ':'" at whatever is (CPython's &&':' in the grammar,
   pegen.c, _PyPegen_expect_forced_token). */
static bool forced(Parser *p, TokenType type)
{
    if (accept(p, type))
        return true;
    error_at_token(p, &p->tok, "expected '%s'", token_text(type));
    return false;
}

/* The ':' that ends an if, elif or while header. If the line ends instead,
   "expected ':'" at the NEWLINE (CPython's invalid_if_stmt). */
static bool header_colon(Parser *p)
{
    if (accept(p, TOK_COLON))
        return true;
    if (at(p, TOK_NEWLINE) && !p->has_ahead)
        error_at_token(p, &p->tok, "expected ':'");
    else
        syntax_error(p);
    return false;
}

/* What CPython calls an expression in its messages about assignment
   (action_helpers.c, _PyPegen_get_expr_name). */
static const char *expr_name(const Expr *e)
{
    switch (e->kind) {
    case Attribute_kind: return "attribute";
    case Subscript_kind: return "subscript";
    case Name_kind: return "name";
    case List_kind: return "list";
    case Tuple_kind: return "tuple";
    case Call_kind: return "function call";
    case BoolOp_kind: case BinOp_kind: case UnaryOp_kind: return "expression";
    case Dict_kind: return "dict literal";
    case Set_kind: return "set display";
    case Compare_kind: return "comparison";
    case IfExp_kind: return "conditional expression";
    case Constant_kind:
        switch (e->v.Constant.kind) {
        case CONST_NONE: return "None";
        case CONST_TRUE: return "True";
        case CONST_FALSE: return "False";
        case CONST_ELLIPSIS: return "ellipsis";
        default: return "literal";
        }
    case Slice_kind:
        break;
    }
    return "expression";
}

/* The first part of a target that cannot be assigned to, or NULL. A name,
   an attribute and a subscript can be; a tuple or list can be if all its
   elements can (action_helpers.c, _PyPegen_get_invalid_target). */
static Expr *invalid_target(Expr *e)
{
    switch (e->kind) {
    case Name_kind: case Attribute_kind: case Subscript_kind:
        return NULL;
    case List_kind: case Tuple_kind: {
        ExprList l = e->kind == List_kind ? e->v.List.elts : e->v.Tuple.elts;
        for (int i = 0; i < l.n; i++) {
            Expr *bad = invalid_target(l.items[i]);
            if (bad)
                return bad;
        }
        return NULL;
    }
    default:
        return e;
    }
}

/* Mark a valid target as assigned to, ctx=Store(), or deleted, ctx=Del(),
   down into tuples and lists. The parts inside an attribute or subscript
   stay Load: in a.b = 1 and del a.b, a is read. */
static void set_ctx(Expr *e, ExprContext ctx)
{
    switch (e->kind) {
    case Name_kind: e->v.Name.ctx = ctx; break;
    case Attribute_kind: e->v.Attribute.ctx = ctx; break;
    case Subscript_kind: e->v.Subscript.ctx = ctx; break;
    case List_kind:
        e->v.List.ctx = ctx;
        for (int i = 0; i < e->v.List.elts.n; i++)
            set_ctx(e->v.List.elts.items[i], ctx);
        break;
    case Tuple_kind:
        e->v.Tuple.ctx = ctx;
        for (int i = 0; i < e->v.Tuple.elts.n; i++)
            set_ctx(e->v.Tuple.elts.items[i], ctx);
        break;
    default:
        break;
    }
}

static void set_store(Expr *e)
{
    set_ctx(e, Store);
}

/* assignment: (target '=')+ star_expressions. Each target was parsed as an
   expression, because the parser cannot know it is a target until it sees
   the '='. Then it is checked and marked Store. */
static Stmt *assignment(Parser *p, Token start, Expr *first)
{
    Vec targets = { 0 };
    Expr *e = first;
    while (at(p, TOK_EQUAL)) {
        Expr *bad = invalid_target(e);
        if (bad) {
            free(targets.items);
            return error_at(p, bad->pos.lineno, bad->pos.col_offset,
                            "cannot assign to %s", expr_name(bad));
        }
        set_store(e);
        vec_push(&targets, e);
        advance(p);
        e = star_expressions(p);
        if (!e) {
            free(targets.items);
            return NULL;
        }
    }
    Stmt *s = new_stmt(p, Assign_kind, start);
    s->v.Assign.targets = vec_exprs(p, &targets);
    s->v.Assign.value = e;
    return s;
}

static const struct { TokenType tok; Operator op; } aug_ops[] = {
    { TOK_PLUSEQUAL, Add }, { TOK_MINEQUAL, Sub }, { TOK_STAREQUAL, Mult },
    { TOK_ATEQUAL, MatMult }, { TOK_SLASHEQUAL, Div }, { TOK_PERCENTEQUAL, Mod },
    { TOK_AMPEREQUAL, BitAnd }, { TOK_VBAREQUAL, BitOr }, { TOK_CIRCUMFLEXEQUAL, BitXor },
    { TOK_LEFTSHIFTEQUAL, LShift }, { TOK_RIGHTSHIFTEQUAL, RShift },
    { TOK_DOUBLESTAREQUAL, Pow }, { TOK_DOUBLESLASHEQUAL, FloorDiv },
};

/* x += 1: one target, and only a name, attribute or subscript. */
static Stmt *aug_assignment(Parser *p, Token start, Expr *target, Operator op)
{
    if (target->kind != Name_kind && target->kind != Attribute_kind &&
        target->kind != Subscript_kind)
        return error_at(p, target->pos.lineno, target->pos.col_offset,
                        "'%s' is an illegal expression for augmented assignment",
                        expr_name(target));
    set_store(target);
    advance(p);
    Expr *value = star_expressions(p);
    if (!value)
        return NULL;
    Stmt *s = new_stmt(p, AugAssign_kind, start);
    s->v.AugAssign.target = target;
    s->v.AugAssign.op = op;
    s->v.AugAssign.value = value;
    return s;
}

static const char *const unsupported_simple[] = {
    "global", "nonlocal", "from", "raise", "assert", NULL
};
static const char *const unsupported_compound[] = {
    "for", "with", "try", "class", "async", NULL
};

static bool reject_statement(Parser *p, const char *const *keywords)
{
    for (int i = 0; keywords[i]; i++)
        if (at_keyword(p, keywords[i])) {
            char what[40];
            snprintf(what, sizeof what, "'%s' statements are", keywords[i]);
            unsupported(p, &p->tok, what);
            return true;
        }
    return false;
}

/* del_stmt: 'del' del_targets, where del_targets is targets separated by
   commas, with an optional comma at the end: del a, b[0] has two targets,
   del (a, b) one, a tuple. Each must be something that can be assigned to,
   and is marked Del. CPython words the error as for assignment, with
   "delete" (invalid_del_stmt in Grammar/python.gram). */
static Stmt *del_stmt(Parser *p, Token start)
{
    advance(p);
    Vec targets = { 0 };
    do {
        Expr *e = expression(p);
        if (!e) {
            free(targets.items);
            return NULL;
        }
        Expr *bad = invalid_target(e);
        if (bad) {
            free(targets.items);
            return error_at(p, bad->pos.lineno, bad->pos.col_offset, "cannot delete %s",
                            expr_name(bad));
        }
        set_ctx(e, Del);
        vec_push(&targets, e);
    } while (accept(p, TOK_COMMA) && starts_expression(p));
    Stmt *s = new_stmt(p, Delete_kind, start);
    s->v.Delete.targets = vec_exprs(p, &targets);
    return s;
}

/* import_name: 'import' NAME (',' NAME)*, without CPython's dotted names
   and "as". */
static Stmt *import_name(Parser *p, Token start)
{
    advance(p);
    Vec names = { 0 };
    do {
        if (!at(p, TOK_NAME) || token_is_keyword(&p->tok)) {
            free(names.items);
            syntax_error(p);
            return NULL;
        }
        Token name = advance(p);
        if (at(p, TOK_DOT) || at_keyword(p, "as")) {
            free(names.items);
            return unsupported(p, &p->tok, at(p, TOK_DOT) ? "dotted module names are"
                                                          : "'as' in imports is");
        }
        Alias *a = arena_alloc(p->arena, sizeof *a);
        a->name = arena_strndup(p->arena, name.start, (size_t)name.len);
        a->pos = (Pos){ name.line, name.col, name.end_line, name.end_col };
        vec_push(&names, a);
    } while (accept(p, TOK_COMMA));
    Stmt *s = new_stmt(p, Import_kind, start);
    s->v.Import.names.n = names.n;
    s->v.Import.names.items = arena_alloc(p->arena, sizeof *s->v.Import.names.items * (size_t)names.n);
    for (int i = 0; i < names.n; i++)
        s->v.Import.names.items[i] = names.items[i];
    free(names.items);
    return s;
}

/* simple_stmt: pass | break | continue | 'return' [star_expressions] | del_stmt
              | import_name | assignment | augmented assignment | star_expressions */
static Stmt *simple_stmt(Parser *p)
{
    Token start = p->tok;
    if (at_keyword(p, "pass") || at_keyword(p, "break") || at_keyword(p, "continue")) {
        decide(p, "simple_stmt", "a Pass, Break or Continue");
        StmtKind kind = at_keyword(p, "pass") ? Pass_kind
                      : at_keyword(p, "break") ? Break_kind : Continue_kind;
        advance(p);
        return new_stmt(p, kind, start);
    }
    if (at_keyword(p, "return")) {
        decide(p, "simple_stmt", "a Return");
        advance(p);
        Expr *value = NULL;
        if (starts_expression(p) && !(value = star_expressions(p)))
            return NULL;
        Stmt *s = new_stmt(p, Return_kind, start);
        s->v.Return.value = value;
        return s;
    }
    if (at_keyword(p, "del")) {
        decide(p, "simple_stmt", "a Delete");
        return del_stmt(p, start);
    }
    if (at_keyword(p, "import")) {
        decide(p, "simple_stmt", "an Import");
        return import_name(p, start);
    }
    if (reject_statement(p, unsupported_simple))
        return NULL;

    decide(p, "simple_stmt", "an expression; what follows it decides the rest");
    Expr *e = star_expressions(p);
    if (!e)
        return NULL;
    if (at(p, TOK_EQUAL)) {
        decide(p, "simple_stmt", "an Assign: the expression was a target");
        return assignment(p, start, e);
    }
    for (size_t i = 0; i < sizeof aug_ops / sizeof aug_ops[0]; i++)
        if (at(p, aug_ops[i].tok)) {
            decide(p, "simple_stmt", "an AugAssign: the expression was its target");
            return aug_assignment(p, start, e, aug_ops[i].op);
        }
    if (at(p, TOK_COLON))
        return unsupported(p, &p->tok, "annotations are");
    decide(p, "simple_stmt", "an Expr statement");
    Stmt *s = new_stmt(p, Expr_kind, start);
    s->v.Expr.value = e;
    return s;
}

/* simple_stmts: simple_stmt (';' simple_stmt)* [';'] NEWLINE */
static bool simple_stmts(Parser *p, Vec *out)
{
    rule(p, "simple_stmts");
    for (;;) {
        Stmt *s = simple_stmt(p);
        if (!s)
            return false;
        vec_push(out, built(p, s));
        if (!accept(p, TOK_SEMI) || at(p, TOK_NEWLINE))
            break;
    }
    if (!at(p, TOK_NEWLINE)) {
        syntax_error(p);
        return false;
    }
    layout(p);
    rule_end(p, "simple_stmts");
    return true;
}

static bool statement(Parser *p, Vec *out);

/* block: NEWLINE INDENT statement+ DEDENT | simple_stmts
   The INDENT and the DEDENT stand where C has { and }. after names the
   statement the block belongs to, for the error when it is missing. */
static bool block(Parser *p, const char *after, int line, StmtList *out)
{
    rule(p, "block");
    Vec body = { 0 };
    if (at(p, TOK_NEWLINE)) {
        layout(p);
        if (!at(p, TOK_INDENT)) {
            error_at_token(p, &p->tok, "expected an indented block after %s on line %d",
                           after, line);
            return false;
        }
        layout(p);
        while (!at(p, TOK_DEDENT))
            if (!statement(p, &body)) {
                free(body.items);
                return false;
            }
        layout(p);
    } else if (!simple_stmts(p, &body)) {
        free(body.items);
        return false;
    }
    *out = vec_stmts(p, &body);
    rule_end(p, "block");
    return true;
}

/* else_block: 'else' &&':' block */
static bool else_block(Parser *p, StmtList *out)
{
    Token kw = advance(p);
    return forced(p, TOK_COLON) && block(p, "'else' statement", kw.line, out);
}

/* if_stmt: 'if' expression ':' block (elif_stmt | [else_block])
   elif_stmt is the same rule with 'elif': its If goes in orelse. */
static Stmt *if_stmt(Parser *p)
{
    bool elif = at_keyword(p, "elif");
    const char *name = elif ? "elif_stmt" : "if_stmt";
    rule(p, name);
    Token start = advance(p);
    Expr *test = expression(p);
    if (!test || !header_colon(p))
        return NULL;
    StmtList body, orelse = { 0, NULL };
    if (!block(p, elif ? "'elif' statement" : "'if' statement", start.line, &body))
        return NULL;
    if (at_keyword(p, "elif")) {
        /* Each elif is an If inside the one before, built by a recursive
           call: count them, like nested operators, to keep the C stack
           (and ast_dump's) within bounds. */
        if (++p->elifs > MAX_PARSE_DEPTH)
            return error_at(p, p->tok.line, p->tok.col, "too many 'elif' clauses");
        Stmt *inner = if_stmt(p);
        p->elifs--;
        if (!inner)
            return NULL;
        orelse.n = 1;
        orelse.items = arena_alloc(p->arena, sizeof *orelse.items);
        orelse.items[0] = inner;
    } else if (at_keyword(p, "else") && !else_block(p, &orelse)) {
        return NULL;
    }
    Stmt *s = new_stmt(p, If_kind, start);
    s->v.If.test = test;
    s->v.If.body = body;
    s->v.If.orelse = orelse;
    built(p, s);
    rule_end(p, name);
    return s;
}

/* while_stmt: 'while' expression ':' block [else_block] */
static Stmt *while_stmt(Parser *p)
{
    rule(p, "while_stmt");
    Token start = advance(p);
    Expr *test = expression(p);
    if (!test || !header_colon(p))
        return NULL;
    StmtList body, orelse = { 0, NULL };
    if (!block(p, "'while' statement", start.line, &body))
        return NULL;
    if (at_keyword(p, "else") && !else_block(p, &orelse))
        return NULL;
    Stmt *s = new_stmt(p, While_kind, start);
    s->v.While.test = test;
    s->v.While.body = body;
    s->v.While.orelse = orelse;
    built(p, s);
    rule_end(p, "while_stmt");
    return s;
}

/* parameters: NAME ['=' expression] (',' NAME ['=' expression])* [','],
   and once one has a default, all that follow must. */
static Arguments *parameters(Parser *p)
{
    Vec args = { 0 }, defaults = { 0 };
    while (!at(p, TOK_RPAR)) {
        if (at(p, TOK_STAR) || at(p, TOK_DOUBLESTAR) || at(p, TOK_SLASH)) {
            unsupported(p, &p->tok, "'*', '**' and '/' in parameters are");
            goto fail;
        }
        if (!at(p, TOK_NAME) || token_is_keyword(&p->tok)) {
            syntax_error(p);
            goto fail;
        }
        Token name = advance(p);
        if (at(p, TOK_COLON)) {
            unsupported(p, &p->tok, "annotations are");
            goto fail;
        }
        Arg *a = arena_alloc(p->arena, sizeof *a);
        a->arg = arena_strndup(p->arena, name.start, (size_t)name.len);
        a->pos = (Pos){ name.line, name.col, name.end_line, name.end_col };
        if (accept(p, TOK_EQUAL)) {
            Expr *d = expression(p);
            if (!d)
                goto fail;
            vec_push(&defaults, d);
        } else if (defaults.n) {
            error_at(p, name.line, name.col,
                     "parameter without a default follows parameter with a default");
            goto fail;
        }
        vec_push(&args, a);
        if (!accept(p, TOK_COMMA))
            break;
    }
    Arguments *r = arena_alloc(p->arena, sizeof *r);
    r->args.n = args.n;
    if (args.n) {
        r->args.items = arena_alloc(p->arena, sizeof *r->args.items * (size_t)args.n);
        memcpy(r->args.items, args.items, sizeof *r->args.items * (size_t)args.n);
    }
    free(args.items);
    r->defaults = vec_exprs(p, &defaults);
    return r;
fail:
    free(args.items);
    free(defaults.items);
    return NULL;
}

/* function_def: 'def' NAME &&'(' [parameters] ')' &&':' block */
static Stmt *function_def(Parser *p)
{
    rule(p, "function_def");
    Token start = advance(p);
    if (!at(p, TOK_NAME) || token_is_keyword(&p->tok))
        return syntax_error(p);
    Token name = advance(p);
    if (!forced(p, TOK_LPAR))
        return NULL;
    Arguments *args = parameters(p);
    if (!args || !expect(p, TOK_RPAR))
        return NULL;
    if (at(p, TOK_RARROW))
        return unsupported(p, &p->tok, "return annotations are");
    StmtList body;
    if (!forced(p, TOK_COLON) || !block(p, "function definition", start.line, &body))
        return NULL;
    Stmt *s = new_stmt(p, FunctionDef_kind, start);
    s->v.FunctionDef.name = arena_strndup(p->arena, name.start, (size_t)name.len);
    s->v.FunctionDef.args = args;
    s->v.FunctionDef.body = body;
    built(p, s);
    rule_end(p, "function_def");
    return s;
}

/* statement: compound_stmt | simple_stmts. Adds what it parsed to out:
   one compound statement, or the simple statements of one line. */
static bool statement(Parser *p, Vec *out)
{
    Stmt *s;
    if (at_keyword(p, "def")) {
        decide(p, "statement", "a FunctionDef");
        s = function_def(p);
    } else if (at_keyword(p, "if")) {
        decide(p, "statement", "an If");
        s = if_stmt(p);
    } else if (at_keyword(p, "while")) {
        decide(p, "statement", "a While");
        s = while_stmt(p);
    } else if (at(p, TOK_AT)) {
        s = unsupported(p, &p->tok, "decorators are");
    } else if (reject_statement(p, unsupported_compound)) {
        s = NULL;
    } else {
        decide(p, "statement", "a line of simple statements");
        return simple_stmts(p, out);
    }
    if (!s)
        return false;
    vec_push(out, s);
    return true;
}

/* After a syntax error CPython reads the rest of the input, and an error
   the tokenizer finds there wins: an unterminated string anywhere, or a
   bracket left open on an earlier line than the syntax error
   (pegen_errors.c, _PyPegen_tokenize_full_source_to_check_for_errors).
   It does not do this after an "unexpected indent". */
static void check_rest_of_input(Parser *p)
{
    if (p->t->error || p->last.type == TOK_INDENT)
        return;                 /* a tokenizer error, or "unexpected indent" */
    while (!p->t->error && next_token(p->t).type != TOK_ENDMARKER)
        ;
    if (!p->t->error || p->t->error_kind == TOKERR_CHAR)
        return;
    if (p->t->error_kind == TOKERR_UNCLOSED && p->t->error_line >= p->error_line)
        return;
    snprintf(p->error_buf, sizeof p->error_buf, "%s", p->t->error);
    p->error_line = p->t->error_line;
    p->error_col = p->t->error_col;
}

Module *parse_module(Parser *p)
{
    Module *m = arena_alloc(p->arena, sizeof *m);
    Vec body = { 0 };
    p->tok = read_token(p);
    step(p, (PStep){ .kind = PSTEP_RULE, .rule = "file" });
    while (!p->error && !at(p, TOK_ENDMARKER))
        if (!statement(p, &body))
            break;
    if (p->error) {
        free(body.items);
        check_rest_of_input(p);
        return NULL;
    }
    m->body = vec_stmts(p, &body);
    step(p, (PStep){ .kind = PSTEP_RULE_END, .rule = "file" });
    return m;
}
