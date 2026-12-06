add_kernel_module(dl2k dl2k.c)
target_include_directories(dl2k PRIVATE .)
target_compile_definitions(dl2k PRIVATE __ENABLE_DEBUG__)
