add_kernel_module(agp_nvidia nvidia.c ../generic/generic.c)
target_include_directories(agp_nvidia PRIVATE .)
target_compile_definitions(agp_nvidia PRIVATE __ENABLE_DEBUG__)
