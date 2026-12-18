# a, b = b, a
        LOAD_CONST   1
        STORE_NAME   a
        LOAD_CONST   2
        STORE_NAME   b
        LOAD_NAME    b
        LOAD_NAME    a
        SWAP         2
        STORE_NAME   a
        STORE_NAME   b
        LOAD_CONST   None
        RETURN_VALUE
