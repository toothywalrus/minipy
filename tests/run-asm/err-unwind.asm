# An error with five values on the stack, one of them a NULL: all are
# given back.
        LOAD_CONST   'deep'
        LOAD_CONST   123456789012345678901234567890
        LOAD_NAME    print
        PUSH_NULL
        BUILD_LIST   0
        LOAD_CONST   1
        BINARY_OP    +
        RETURN_VALUE
