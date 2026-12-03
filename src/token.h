/* Token types and the token record.
 *
 * The names are CPython's, from Grammar/Tokens, so `minipy --tokens` can be
 * diffed against `python3 -m tokenize -e`. Keywords are not token types:
 * `if` is a NAME, and the parser decides what it means.
 */
#ifndef MINIPY_TOKEN_H
#define MINIPY_TOKEN_H

/* X(name, text): text is the operator's spelling, or NULL for the kinds
   whose text varies. */
#define TOKEN_TYPES(X)                                                    \
    X(ENDMARKER, NULL) X(NAME, NULL) X(NUMBER, NULL) X(STRING, NULL)      \
    X(NEWLINE, NULL) X(INDENT, NULL) X(DEDENT, NULL)                      \
    X(LPAR, "(") X(RPAR, ")") X(LSQB, "[") X(RSQB, "]")                   \
    X(LBRACE, "{") X(RBRACE, "}") X(COLON, ":") X(COMMA, ",")             \
    X(SEMI, ";") X(PLUS, "+") X(MINUS, "-") X(STAR, "*") X(SLASH, "/")    \
    X(VBAR, "|") X(AMPER, "&") X(LESS, "<") X(GREATER, ">")               \
    X(EQUAL, "=") X(DOT, ".") X(PERCENT, "%") X(EQEQUAL, "==")            \
    X(NOTEQUAL, "!=") X(LESSEQUAL, "<=") X(GREATEREQUAL, ">=")            \
    X(TILDE, "~") X(CIRCUMFLEX, "^") X(LEFTSHIFT, "<<")                   \
    X(RIGHTSHIFT, ">>") X(DOUBLESTAR, "**") X(PLUSEQUAL, "+=")            \
    X(MINEQUAL, "-=") X(STAREQUAL, "*=") X(SLASHEQUAL, "/=")              \
    X(PERCENTEQUAL, "%=") X(AMPEREQUAL, "&=") X(VBAREQUAL, "|=")          \
    X(CIRCUMFLEXEQUAL, "^=") X(LEFTSHIFTEQUAL, "<<=")                     \
    X(RIGHTSHIFTEQUAL, ">>=") X(DOUBLESTAREQUAL, "**=")                   \
    X(DOUBLESLASH, "//") X(DOUBLESLASHEQUAL, "//=") X(AT, "@")            \
    X(ATEQUAL, "@=") X(RARROW, "->") X(ELLIPSIS, "...")                   \
    X(COLONEQUAL, ":=") X(ERRORTOKEN, NULL)

#define AS_ENUM(name, text) TOK_##name,
typedef enum { TOKEN_TYPES(AS_ENUM) TOK__COUNT } TokenType;
#undef AS_ENUM

typedef struct {
    TokenType type;
    const char *start;      /* into the source buffer; not NUL-terminated */
    int len;
    int line, col;          /* 1-based line, 0-based column, in bytes */
    int end_line, end_col;
} Token;

const char *token_name(TokenType type);
const char *token_text(TokenType type);    /* NULL unless an operator */

#endif
