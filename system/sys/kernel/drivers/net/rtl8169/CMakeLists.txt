add_kernel_module(r8169 r8169.c)
target_compile_definitions(r8169 PRIVATE __ENABLE_DEBUG__)
