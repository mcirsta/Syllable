/*
 * libinstall: puts Syllable on a disk. It asks nothing; the installer's
 * window collects the choices and shows the progress.
 *
 * The disk is laid out as image/syllable.img is (tools/make-disk.sh): an MBR
 * with a FAT boot partition of 16 MiB from 1 MiB, holding Limine, its
 * configuration, the kernel and the drivers, and an afs root filling the
 * rest. Limine starts it with a BIOS. Whatever the disk held is lost.
 */
#ifndef _INSTALL_H
#define _INSTALL_H

#ifdef __cplusplus
extern "C" {
#endif

/* Told what is being done, with how much of the whole is done, 0 to 100. */
typedef void install_progress_t(const char *step, int percent, void *data);

struct install_source {
	const char *boot;	/* the boot partition of the running system, as a device */
	const char *root;	/* the root of the running system, a directory */
	const char *limine;	/* Limine's installer, a program */
};

/* Puts the system of __source on the whole disk __disk, a raw device such as
 * /dev/disk/ata/hdb/raw. Returns 0, or -1 with errno set and a line saying
 * what failed in __error (of __size bytes). */
int install_system(const char *disk, const struct install_source *source,
    install_progress_t *progress, void *data, char *error, unsigned long size);

#ifdef __cplusplus
}
#endif

#endif
