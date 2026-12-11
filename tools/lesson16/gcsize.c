/* The size of minipy's GCHead on this machine. */
#include <stdio.h>
#include "gc.h"

int main(void)
{
    printf("sizeof(GCHead) = %zu, sizeof(Object) = %zu\n", sizeof(GCHead), sizeof(Object));
    return 0;
}
