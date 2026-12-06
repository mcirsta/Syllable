add_kernel_module(bios bdd.c)
target_compile_definitions(bios PRIVATE __BDD_EXTERNAL)
