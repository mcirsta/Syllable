
/*
 *  linux/lib/vsprintf.c
 *
 *  Copyright (C) 1991, 1992  Linus Torvalds
 */

/* vsprintf.c -- Lars Wirzenius & Linus Torvalds. */

/*
 * Wirzenius wrote this portably, Torvalds fucked it up :-)
 */

#include <kernel/types.h>
#include <kernel/stdlib.h>
#include <kernel/ctype.h>

unsigned long simple_strtoul( const char *cp, char **endp, unsigned int base )
{
	unsigned long result = 0, value;

	if ( !base )
	{
		base = 10;
		if ( *cp == '0' )
		{
			base = 8;
			cp++;
			if ( ( *cp == 'x' ) && isxdigit( cp[1] ) )
			{
				cp++;
				base = 16;
			}
		}
	}
	while ( isxdigit( *cp ) && ( value = isdigit( *cp ) ? *cp - '0' : ( islower( *cp ) ? toupper( *cp ) : *cp ) - 'A' + 10 ) < base )
	{
		result = result * base + value;
		cp++;
	}
	if ( endp )
		*endp = ( char * )cp;
	return result;
}

/* we use this so that we can do without the ctype library */
#define is_digit(c)	((c) >= '0' && (c) <= '9')

static int skip_atoi( const char **s )
{
	int i = 0;

	while ( is_digit( **s ) )
		i = i * 10 + *( ( *s )++ ) - '0';
	return i;
}

#define ZEROPAD	1		/* pad with zero */
#define SIGN	2		/* unsigned/signed long */
#define PLUS	4		/* show plus */
#define SPACE	8		/* space if plus */
#define LEFT	16		/* left justified */
#define SPECIAL	32		/* 0x */
#define LARGE	64		/* use 'ABCDEF' instead of 'abcdef' */

#define do_div(n,base) ({ \
int __res; \
  __res = ((unsigned long long) n) % (unsigned) base; \
  n = ((unsigned long long) n) / (unsigned) base; \
  __res; })

/* Stores a character if it is before the end of the buffer; the place goes
   on either way, so that the length of the whole text is known. */
#define PUT( c ) do { char __c = ( c ); if ( str < end ) *str = __c; ++str; } while ( 0 )

static char *number( char *str, char *end, long long num, int base, int size, int precision, int type )
{
	char c, sign, tmp[140];
	const char *digits = "0123456789abcdefghijklmnopqrstuvwxyz";
	int i;

	if ( type & LARGE )
		digits = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";
	if ( type & LEFT )
		type &= ~ZEROPAD;
	if ( base < 2 || base > 36 )
		return str;
	c = ( type & ZEROPAD ) ? '0' : ' ';
	sign = 0;
	if ( type & SIGN )
	{
		if ( num < 0 )
		{
			sign = '-';
			num = -num;
			size--;
		}
		else if ( type & PLUS )
		{
			sign = '+';
			size--;
		}
		else if ( type & SPACE )
		{
			sign = ' ';
			size--;
		}
	}
	if ( type & SPECIAL )
	{
		if ( base == 16 )
			size -= 2;
		else if ( base == 8 )
			size--;
	}
	i = 0;
	if ( num == 0 )
		tmp[i++] = '0';
	else
		while ( num != 0 )
			tmp[i++] = digits[do_div( num, base )];
	if ( i > precision )
		precision = i;
	size -= precision;
	if ( !( type & ( ZEROPAD + LEFT ) ) )
		while ( size-- > 0 )
			PUT( ' ' );
	if ( sign )
		PUT( sign );

	if ( type & SPECIAL )
	{
		if ( base == 8 )
			PUT( '0' );
		else if ( base == 16 )
		{
			PUT( '0' );
			PUT( digits[33] );
		}
	}

	if ( !( type & LEFT ) )
		while ( size-- > 0 )
			PUT( c );
	while ( i < precision-- )
		PUT( '0' );
	while ( i-- > 0 )
		PUT( tmp[i] );
	while ( size-- > 0 )
		PUT( ' ' );
	return str;
}

/**
 * Formats into a buffer of size bytes. Nothing is written past it, and what
 * is written ends with a 0 unless size is 0.
 * \return the length the whole text has, as in C99: it was cut short if
 *     this is size or more.
 */
int vsnprintf( char *buf, size_t size, const char *fmt, va_list args )
{
	char *end;
	int len;
	unsigned long long num;
	int i, base;
	char *str;
	const char *s;

	int flags;		/* flags to number() */

	int field_width;	/* width of output field */
	int precision;		/* min. # of digits for integers; max
				   number of chars for from string */
	int qualifier;		/* 'h', 'l', or 'L' for integer fields */

	/* vsprintf() gives no bound: the end stays within the address space */
	if ( size > ( size_t )-1 - ( uintptr_t )buf )
		size = ( size_t )-1 - ( uintptr_t )buf;
	end = buf + size;

	for ( str = buf; *fmt; ++fmt )
	{
		if ( *fmt != '%' )
		{
			PUT( *fmt );
			continue;
		}

		/* process flags */
		flags = 0;
	      repeat:
		++fmt;		/* this also skips first '%' */
		switch ( *fmt )
		{
		case '-':
			flags |= LEFT;
			goto repeat;
		case '+':
			flags |= PLUS;
			goto repeat;
		case ' ':
			flags |= SPACE;
			goto repeat;
		case '#':
			flags |= SPECIAL;
			goto repeat;
		case '0':
			flags |= ZEROPAD;
			goto repeat;
		}

		/* get field width */
		field_width = -1;
		if ( is_digit( *fmt ) )
			field_width = skip_atoi( &fmt );
		else if ( *fmt == '*' )
		{
			++fmt;
			/* it's the next argument */
			field_width = va_arg( args, int );

			if ( field_width < 0 )
			{
				field_width = -field_width;
				flags |= LEFT;
			}
		}

		/* get the precision */
		precision = -1;
		if ( *fmt == '.' )
		{
			++fmt;
			if ( is_digit( *fmt ) )
				precision = skip_atoi( &fmt );
			else if ( *fmt == '*' )
			{
				++fmt;
				/* it's the next argument */
				precision = va_arg( args, int );
			}
			if ( precision < 0 )
				precision = 0;
		}

		/* get the conversion qualifier */
		qualifier = -1;
		if ( *fmt == 'h' || *fmt == 'l' || *fmt == 'L' || *fmt == 'z' )
		{
			qualifier = *fmt;
			++fmt;
		}

		/* default base */
		base = 10;

		switch ( *fmt )
		{
		case 'c':
			if ( !( flags & LEFT ) )
				while ( --field_width > 0 )
					PUT( ' ' );
			PUT( ( unsigned char )va_arg( args, int ) );

			while ( --field_width > 0 )
				PUT( ' ' );
			continue;

		case 's':
			s = va_arg( args, char * );

			if ( !s )
				s = "<NULL>";

			len = strnlen( s, precision );

			if ( !( flags & LEFT ) )
				while ( len < field_width-- )
					PUT( ' ' );
			for ( i = 0; i < len; ++i )
				PUT( *s++ );
			while ( len < field_width-- )
				PUT( ' ' );
			continue;

		case 'p':
			if ( field_width == -1 )
			{
				field_width = 2 * sizeof( void * );
				flags |= ZEROPAD;
			}
			else
			{
				field_width -= 2;	// "0x"
			}
			PUT( '0' );  PUT( 'x' );
			str = number( str, end, ( unsigned long )va_arg( args, void * ), 16, field_width, precision, flags );

			continue;


		case 'n':
			/* Nothing is stored, as in Linux since 3.13: no kernel
			   code uses it, and a format that comes from a program
			   (sys_DebugPrint()) could write where it liked with
			   it. Its argument is taken. */
			if ( qualifier == 'l' )
				( void )va_arg( args, long * );
			else if ( qualifier == 'L' )
				( void )va_arg( args, long long * );
			else
				( void )va_arg( args, int * );
			continue;
/* remove "%f" support -- if you must use floats in the kernel, cast to int and use "%d" instead
		case 'f':
			num = va_arg( args, double );

			flags |= SIGN;
			str = number( str, end, num, 10, field_width, precision, flags );
//      break;
			continue;
 */
			/* integer number formats - set up the flags and "break" */
		case 'o':
			base = 8;
			break;

		case 'X':
			flags |= LARGE;
		case 'x':
			base = 16;
			break;

		case 'd':
		case 'i':
			flags |= SIGN;
		case 'u':
			break;

		default:
			if ( *fmt != '%' )
				PUT( '%' );
			if ( *fmt )
				PUT( *fmt );
			else
				--fmt;
			continue;
		}
		if ( qualifier == 'l' )
		{
			num = va_arg( args, unsigned long );
			if ( flags & SIGN )
				num = (signed long) num;
		}
		else if ( qualifier == 'L' )
			num = va_arg( args, long long );

		else if ( qualifier == 'h' )
		{
			num = (unsigned short) va_arg( args, int );
			if ( flags & SIGN )
				num = (signed short) num;
		}
		else if ( flags & SIGN )
			num = va_arg( args, int );

		else
			num = va_arg( args, unsigned int );

		str = number( str, end, num, base, field_width, precision, flags );
	}
	if ( size > 0 )
	{
		if ( str < end )
			*str = '\0';
		else
			end[-1] = '\0';
	}
	return str - buf;
}

int vsprintf( char *buf, const char *fmt, va_list args )
{
	return vsnprintf( buf, ( ~0U ) >> 1, fmt, args );
}

int snprintf( char *buf, size_t size, const char *fmt, ... )
{
	va_list args;
	int i;

	va_start( args, fmt );
	i = vsnprintf( buf, size, fmt, args );
	va_end( args );
	return i;
}

int sprintf( char *buf, const char *fmt, ... )
{
	va_list args;
	int i;

	va_start( args, fmt );
	i = vsprintf( buf, fmt, args );
	va_end( args );
	return i;
}
