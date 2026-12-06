add_kernel_module(agp_via via.c ../generic/generic.c)
target_include_directories(agp_via PRIVATE .)
target_compile_definitions(agp_via PRIVATE __ENABLE_DEBUG__)
