add_kernel_module(agp_sis sis.c ../generic/generic.c)
target_include_directories(agp_sis PRIVATE .)
target_compile_definitions(agp_sis PRIVATE __ENABLE_DEBUG__)
