/* Literals: from the text of a STRING or NUMBER token to a value, and from
 * a value back to the text Python's repr() prints, for --ast.
 */
#ifndef MINIPY_LITERAL_H
#define MINIPY_LITERAL_H

#include <stddef.h>
#include "arena.h"

/* Decode one STRING token's text, quotes included, appending the UTF-8
   bytes of its value to *out (an arena buffer that grows). Returns NULL, or
   an error message for an escape minipy rejects. */
const char *decode_string(Arena *a, const char *text, int len, char **out, int *out_len);

/* Python's repr() of a float and of a str (given as UTF-8). str_repr's
   result is malloc'ed. */
void float_repr(char *buf, size_t size, double x);
char *str_repr(const char *s, int len);

#endif
