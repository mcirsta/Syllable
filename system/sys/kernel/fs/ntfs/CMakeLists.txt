add_kernel_module(ntfs ntfs.c util.c inode.c attr.c unistr.c support.c super.c dir.c)
target_include_directories(ntfs PRIVATE .)
target_compile_definitions(ntfs PRIVATE __ENABLE_DEBUG__)
