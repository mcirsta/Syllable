add_kernel_module(afs afs.c balloc.c afs_inode.c attribs.c index.c journal.c
    stream.c btree.c bt_delete.c keycmp.c)
target_compile_definitions(afs PRIVATE __LOADABLE__)

# Behaviour test for keycmp.c, run as a static 32-bit Linux program.
add_executable(afs_keycmp_test tests/keycmp_test.c keycmp.c)
target_link_libraries(afs_keycmp_test PRIVATE kernel_cflags gcc)
target_link_options(afs_keycmp_test PRIVATE -m32 -nostdlib -static)
add_test(NAME afs_keycmp_test COMMAND afs_keycmp_test)
