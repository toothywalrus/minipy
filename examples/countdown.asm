# x = 3
# while x:
#     print(x)
#     x = x - 1
        LOAD_CONST        3
        STORE_NAME        x
again:  LOAD_NAME         x
        TO_BOOL
        POP_JUMP_IF_FALSE done
        LOAD_NAME         print
        PUSH_NULL
        LOAD_NAME         x
        CALL              1
        POP_TOP
        LOAD_NAME         x
        LOAD_CONST        1
        BINARY_OP         -
        STORE_NAME        x
        JUMP              again
done:   LOAD_CONST        None
        RETURN_VALUE
