/* Shared by the afs tools for the build host (host_io.c). */
#ifndef __F_AFS_HOST_IO_H__
#define __F_AFS_HOST_IO_H__

extern int g_bVerbose;	/* show all that the driver logs */
extern long long g_nVolumeBase;	/* where the volume starts in the image, for the driver */

int copy_in( const char *pzFrom, const char *pzTo );
int copy_out( const char *pzFrom, const char *pzTo );
int list( const char *pzPath );

#endif
