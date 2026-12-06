add_kernel_module(ext2 ext2.c)
target_include_directories(ext2 PRIVATE ..)
target_compile_options(ext2 PRIVATE -Wno-multichar)
