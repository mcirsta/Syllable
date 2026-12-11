add_kernel_module(fatfs dosfs.c format.c dir.c dlist.c fat.c file.c iter.c util.c
    vcache.c version.c attr.c textencoding/encodings.c
    textencoding/EncodingConversions.c textencoding/UnicodeMappings.c)
target_include_directories(fatfs PRIVATE textencoding ..)
target_compile_options(fatfs PRIVATE -Wno-multichar)
