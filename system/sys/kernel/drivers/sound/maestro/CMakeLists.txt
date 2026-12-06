add_kernel_module(maestro maestro.c)
target_include_directories(maestro PRIVATE .)
target_compile_definitions(maestro PRIVATE __ENABLE_DEBUG__)
