/*
 * Position-independent code for i386 that gcc builds with the stack
 * protector calls __stack_chk_fail_local(), a function that must be inside
 * the program or library itself. libc.so cannot give it; a compiler built
 * for musl links a small static library with it, and so does
 * musl-gcc-dynamic.specs.in, with this file.
 */

extern void __stack_chk_fail( void );

__attribute__((visibility("hidden"))) void __stack_chk_fail_local( void )
{
	__stack_chk_fail();
}
