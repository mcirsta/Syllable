add_kernel_module(ymfpci ymfpci.c ac97_codec.c)
target_include_directories(ymfpci PRIVATE .)
target_compile_definitions(ymfpci PRIVATE __ENABLE_DEBUG__ DEBUG_LIMIT=KERN_INFO)
