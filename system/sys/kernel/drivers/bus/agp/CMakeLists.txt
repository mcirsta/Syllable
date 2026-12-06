add_kernel_module(agp agp.c)
target_include_directories(agp PRIVATE .)
target_compile_definitions(agp PRIVATE __ENABLE_DEBUG__)
