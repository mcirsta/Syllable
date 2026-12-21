/*
 * Changing the files of /etc, for the admin service (files.c)
 */
#ifndef _FILES_H
#define _FILES_H

#include <stdio.h>
#include <sys/types.h>

/* Writes what is to stand for a line of the old file, without its end;
 * pzLine is NULL after the last one */
typedef void line_function( FILE *psFile, char *pzLine, void *pArgument );

/* Has pWrite write the file anew beside the old one, line by line, and
 * renames it over that, so that there is always a whole one. A file that is
 * not there has no lines. Returns 0 or an errno value. */
int rewrite_file( const char *pzPath, mode_t nMode, line_function *pWrite, void *pArgument );

/* Makes pzPath a link to pzTarget, in place of the link or file that it is.
 * Returns 0 or an errno value. */
int replace_link( const char *pzTarget, const char *pzPath );

#endif
