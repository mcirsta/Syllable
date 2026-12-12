/*
 * Position-independent code for i386 that gcc builds with the stack
 * protector calls __stack_chk_fail_local(), a function that must be inside
 * the program or library itself. libc.so cannot give it. build-musl.sh
 * installs this file as libssp_nonshared.a beside musl, where our GCC for
 * musl links it into everything (tools/gcc-patches), and
 * musl-gcc-dynamic.specs.in links it too.
 */

extern void __stack_chk_fail( void );

__attribute__((visibility("hidden"))) void __stack_chk_fail_local( void )
{
	__stack_chk_fail();
}
