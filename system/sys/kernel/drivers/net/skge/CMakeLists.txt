add_kernel_module(skge skge.c)
target_include_directories(skge PRIVATE .)
target_compile_definitions(skge PRIVATE __ENABLE_DEBUG__)
