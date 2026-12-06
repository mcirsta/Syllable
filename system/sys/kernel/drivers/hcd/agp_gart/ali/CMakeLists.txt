add_kernel_module(agp_ali ali.c ../generic/generic.c)
target_include_directories(agp_ali PRIVATE .)
target_compile_definitions(agp_ali PRIVATE __ENABLE_DEBUG__)
