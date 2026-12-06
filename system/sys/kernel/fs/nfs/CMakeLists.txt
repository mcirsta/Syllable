add_kernel_module(nfs nfs.c)
target_compile_options(nfs PRIVATE -Wno-multichar)
