add_kernel_module(tg3 tg3.c)
target_include_directories(tg3 PRIVATE .)
target_compile_definitions(tg3 PRIVATE __ENABLE_DEBUG__)
