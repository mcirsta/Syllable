# Syllable kernel (i386). Builds the same objects as the old Makefile.
# Included from ../CMakeLists.txt.

find_program(NASM nasm REQUIRED)

set(GEN_DIR ${CMAKE_CURRENT_BINARY_DIR}/gen)
file(MAKE_DIRECTORY ${GEN_DIR}/objs)

# Settings for code that is part of the kernel itself.
option(SYLLABLE_SWAP_TEST "Enable test-only eviction and disk error injection" OFF)
if(SYLLABLE_SWAP_TEST)
    set_property(SOURCE swap.c syllable_calls.c linux_calls.c APPEND PROPERTY COMPILE_DEFINITIONS SYLLABLE_SWAP_TEST)
endif()

add_library(kernel_flags INTERFACE)
target_link_libraries(kernel_flags INTERFACE kernel_cflags)
target_compile_definitions(kernel_flags INTERFACE __BUILD_KERNEL__)

# The lock order checker (lockorder.c): reports locks that are taken in two
# orders. For looking for faults, not for a kernel that is used: every lock
# costs more, and the call paths it prints need frame pointers.
option(SYLLABLE_LOCK_ORDER "Check the order in which the kernel takes its locks" OFF)
if(SYLLABLE_LOCK_ORDER)
    target_compile_definitions(kernel_flags INTERFACE __LOCK_ORDER_CHECK__)
    target_compile_options(kernel_flags INTERFACE -fno-omit-frame-pointer)
    set(LOCK_ORDER_SOURCES lockorder.c)
endif()
target_include_directories(kernel_flags INTERFACE ${CMAKE_CURRENT_SOURCE_DIR} ${GEN_DIR})

# KASAN (Debug): its own code and the allocators, which write what the
# checks read, are not checked: they are built apart.
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(KMALLOC_SOURCE "")
    set(MMAN_SOURCE "")
    add_library(kernel_objs_unchecked OBJECT kasan.c kmalloc.c mman.c)
    target_link_libraries(kernel_objs_unchecked PRIVATE kernel_flags kernel_kasan)
    set(UNCHECKED_OBJECTS $<TARGET_OBJECTS:kernel_objs_unchecked>)
    set(KASAN_TEST_SOURCE kasan_test.c debugcheck.c)
    set(KASAN_LINK_SCRIPT -T ${CMAKE_CURRENT_SOURCE_DIR}/kasan.lnk)
    set(KASAN_LINK_DEPENDS kasan.lnk)
else()
    set(KMALLOC_SOURCE kmalloc.c)
    set(MMAN_SOURCE mman.c)
    set(UNCHECKED_OBJECTS "")
endif()

# SMP startup code: real-mode binary, included by smp.c as a hex list.
add_custom_command(
    OUTPUT ${GEN_DIR}/objs/smp_entry.hex
    COMMAND ${NASM} ${CMAKE_CURRENT_SOURCE_DIR}/smp_entry.asm -o ${GEN_DIR}/smp_entry.bin
    COMMAND ${CMAKE_COMMAND} -DIN=${GEN_DIR}/smp_entry.bin -DOUT=${GEN_DIR}/objs/smp_entry.hex
            -P ${CMAKE_CURRENT_SOURCE_DIR}/bintohex.cmake
    DEPENDS smp_entry.asm bintohex.cmake
    VERBATIM)

set(ASM_SOURCES intel.s syscall.s)
# The old rules ran .s files through the C preprocessor.
set_source_files_properties(${ASM_SOURCES} PROPERTIES
    COMPILE_OPTIONS "-x;assembler-with-cpp")

add_library(kernel_objs OBJECT
    ${ASM_SOURCES} ${LOCK_ORDER_SOURCES} ${KASAN_TEST_SOURCE}
    cpuid.c descriptors.c kernel.c dbconsole.c ksyms.c init.c fork.c
    debug.c timer.c process.c threads.c sema.c msgport.c memory.c
    smp.c apic.c ioapic.c udelay.c fault.c exec.c linux_calls.c syllable_calls.c pci.c pgroup.c ${KMALLOC_SOURCE} swap.c dma.c
    elf.c timecalc.c virt86.c irq.c array.c schedule.c psignals.c ${MMAN_SOURCE}
    areas.c dma_map.c deferred.c vmalloc.c pagefault.c bcache.c bcalloc.c random.c
    devices.c config.c save_i387.c resource.c version.c
    lib/ct_flags.c lib/ct_upper.c lib/ct_lower.c lib/vsprintf.c lib/string.c
    lib/strstr.c lib/qsort.c lib/gcc34_memcpy.c lib/strlcpy.c lib/strlcat.c
    vfs/vfs.c vfs/inode.c vfs/nodemonitor.c vfs/attributes.c vfs/flock.c
    vfs/root.c vfs/dev.c vfs/procfs.c vfs/fifo.c vfs/pty.c tty.c futex.c linux_exec.c
    net/core.c net/interface.c net/route.c net/ip.c net/udp.c net/tcp.c
    net/tcp_input.c net/tcp_output.c net/socket.c net/packets.c net/raw.c net/netlink.c net/local.c
    nls/nls_conv.c nls/nls_iso8859-1.c nls/nls_iso8859-2.c nls/nls_iso8859-3.c
    nls/nls_ascii.c nls/nls_utf16.c nls/nls_cp1250.c nls/nls_cp1251.c
    nls/nls_cp1255.c nls/nls_koi8-u.c nls/nls_koi8-r.c nls/nls_cp437.c
    nls/nls_cp850.c nls/nls_cp852.c
    ${GEN_DIR}/objs/smp_entry.hex)
target_link_libraries(kernel_objs PRIVATE kernel_flags kernel_kasan)
target_compile_options(kernel_objs PRIVATE $<$<COMPILE_LANGUAGE:C>:${KASAN_FLAGS}>)

# kernel.so is linked as the old Makefile did: ld with the kernel's own
# linker script, plus libgcc for the 64-bit division helpers.
# noseparate-code: one text segment that starts at 1 MB, as old linkers made
# it. The default now adds a headers-only segment with a load address just
# below 1 MB, and a boot loader that honours it writes over the BIOS ROM.
add_custom_command(
    OUTPUT kernel.so
    COMMAND ${CMAKE_LINKER} -m elf_i386 -z noseparate-code
            ${KASAN_LINK_SCRIPT} -T ${CMAKE_CURRENT_SOURCE_DIR}/kernel.lnk
            $<TARGET_OBJECTS:kernel_objs> ${UNCHECKED_OBJECTS} -o kernel.so ${LIBGCC}
    DEPENDS kernel_objs $<TARGET_OBJECTS:kernel_objs> ${UNCHECKED_OBJECTS} kernel.lnk ${KASAN_LINK_DEPENDS}
    COMMAND_EXPAND_LISTS VERBATIM)
add_custom_target(kernel ALL DEPENDS kernel.so)

# libkernel.so is what drivers link against. It only carries the names the
# kernel exports: one empty function per KSYMBOL line of ksyms.c. The kernel
# never loads it.
add_custom_command(
    OUTPUT ${GEN_DIR}/kernel.exports.c
    COMMAND ${CMAKE_COMMAND} -DIN=${CMAKE_CURRENT_SOURCE_DIR}/ksyms.c
            -DOUT=${GEN_DIR}/kernel.exports.c
            -P ${CMAKE_CURRENT_SOURCE_DIR}/ksyms_stub.cmake
    DEPENDS ksyms.c ksyms_stub.cmake
    VERBATIM)
add_library(kernel_stub SHARED ${GEN_DIR}/kernel.exports.c)
set_target_properties(kernel_stub PROPERTIES OUTPUT_NAME kernel)
# -w: the stubs share names with compiler built-ins (memcpy, ...).
target_compile_options(kernel_stub PRIVATE -m32 -ffreestanding -w)
target_link_options(kernel_stub PRIVATE -m32 -nostdlib)

# Behaviour test for lib/ and timecalc.c: the same sources and flags as the kernel, run as a
# static 32-bit Linux program (see tests/lib_test.c).
add_executable(lib_test tests/lib_test.c timecalc.c
    lib/ct_flags.c lib/ct_upper.c lib/ct_lower.c lib/vsprintf.c lib/string.c
    lib/strstr.c lib/qsort.c lib/gcc34_memcpy.c lib/strlcpy.c lib/strlcat.c)
target_link_libraries(lib_test PRIVATE kernel_flags gcc)
target_link_options(lib_test PRIVATE -m32 -nostdlib -static)
add_test(NAME lib_test COMMAND lib_test)
