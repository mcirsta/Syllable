/*
 * libinstall: puts Syllable on a disk (install.h).
 *
 * The steps: a new partition table, a FAT file system on the boot partition
 * and an afs one on the root, the running system's boot partition and root
 * copied there, the root's identifier in limine.conf, and Limine's boot
 * sector by Limine's own installer.
 */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <sys/xattr.h>
#include <syllable/filesystem.h>

#include "install.h"

#define SECTOR		512
#define BOOT_START	2048		/* 1 MiB */
#define BOOT_SECTORS	32768		/* 16 MiB */
#define ROOT_START	( BOOT_START + BOOT_SECTORS )
#define ROOT_MIN	( 64 * 2048 )	/* 64 MiB */

#define MNT_SRC_BOOT	"/tmp/install-source-boot"
#define MNT_BOOT	"/tmp/install-boot"
#define MNT_ROOT	"/tmp/install-root"

struct job {
	install_progress_t *progress;
	void *data;
	char *error;
	unsigned long size;
	long files;		/* in the root, counted before the copy */
	long copied;
	int percent;		/* the last told */
};

static int fail(struct job *job, const char *fmt, ...)
{
	int saved = errno;
	va_list ap;

	if (job->error != NULL && job->size > 0) {
		va_start(ap, fmt);
		vsnprintf(job->error, job->size, fmt, ap);
		va_end(ap);
	}
	errno = saved;
	return -1;
}

static void tell(struct job *job, const char *step, int percent)
{
	job->percent = percent;
	if (job->progress != NULL)
		job->progress(step, percent, job->data);
}

/* /dev/disk/ata/hdb/raw and 1 give /dev/disk/ata/hdb/1 */
static int partition_path(const char *disk, int n, char *buf, size_t len)
{
	const char *slash = strrchr(disk, '/');

	if (slash == NULL || strcmp(slash, "/raw") != 0)
		return -1;
	if (snprintf(buf, len, "%.*s/%d", (int)(slash - disk), disk, n) >= (int)len)
		return -1;
	return 0;
}

static void put32(uint8_t *p, uint32_t v)
{
	p[0] = v;
	p[1] = v >> 8;
	p[2] = v >> 16;
	p[3] = v >> 24;
}

static void mbr_entry(uint8_t *e, int active, int type, uint32_t start, uint32_t count)
{
	e[0] = active ? 0x80 : 0;
	/* CHS fields as "use the LBA ones" */
	e[1] = 0xfe;
	e[2] = 0xff;
	e[3] = 0xff;
	e[4] = type;
	e[5] = 0xfe;
	e[6] = 0xff;
	e[7] = 0xff;
	put32(e + 8, start);
	put32(e + 12, count);
}

static int write_partitions(struct job *job, const char *disk, uint32_t *id)
{
	uint8_t mbr[SECTOR];
	uint64_t size;
	uint64_t sectors;
	int fd;

	fd = open(disk, O_RDWR);
	if (fd < 0)
		return fail(job, "cannot open %s: %s", disk, strerror(errno));
	if (ioctl(fd, BLKGETSIZE64, &size) < 0) {
		close(fd);
		return fail(job, "no size for %s: %s", disk, strerror(errno));
	}
	sectors = size / SECTOR;
	if (sectors < ROOT_START + ROOT_MIN) {
		close(fd);
		errno = ENOSPC;
		return fail(job, "%s is too small: it has %llu MiB, %d are needed",
		    disk, (unsigned long long)(size >> 20), (ROOT_START + ROOT_MIN) / 2048);
	}
	if (sectors > 0xffffffffULL)
		sectors = 0xffffffffULL;	/* the most an MBR can name */

	/* a new identifier, which the kernel finds the root by */
	*id = 0;
	{
		int r = open("/dev/random", O_RDONLY);

		if (r >= 0) {
			if (read(r, id, sizeof(*id)) != sizeof(*id))
				*id = 0;
			close(r);
		}
		if (*id == 0) {
			struct timeval tv;

			gettimeofday(&tv, NULL);
			*id = (uint32_t)tv.tv_sec ^ ((uint32_t)tv.tv_usec << 12) ^ (uint32_t)getpid();
		}
	}

	memset(mbr, 0, sizeof(mbr));
	put32(mbr + 440, *id);
	mbr_entry(mbr + 446, 1, 0x0e, BOOT_START, BOOT_SECTORS);
	mbr_entry(mbr + 462, 0, 0x2a, ROOT_START, (uint32_t)(sectors - ROOT_START));
	mbr[510] = 0x55;
	mbr[511] = 0xaa;
	if (pwrite(fd, mbr, SECTOR, 0) != SECTOR || fsync(fd) < 0) {
		close(fd);
		return fail(job, "cannot write the partition table of %s: %s", disk, strerror(errno));
	}
	if (ioctl(fd, BLKRRPART) < 0) {
		close(fd);
		return fail(job, "%s did not read its new partition table: %s", disk, strerror(errno));
	}
	close(fd);
	return 0;
}

/* --- copying ------------------------------------------------------------ */

static int copy_attributes(struct job *job, int from, int to, const char *path)
{
	char names[4096];
	ssize_t len;
	char *n;

	len = flistxattr(from, names, sizeof(names));
	if (len < 0)
		return errno == ENOTSUP ? 0 : fail(job, "cannot list the attributes of %s: %s", path, strerror(errno));
	for (n = names; n < names + len; n += strlen(n) + 1) {
		struct attr_info info;
		void *value;
		ssize_t got;

		if (strncmp(n, "user.", 5) != 0)
			continue;
		if (stat_attr(from, n + 5, &info) < 0)
			return fail(job, "no attribute %s of %s: %s", n + 5, path, strerror(errno));
		value = malloc(info.ai_size > 0 ? info.ai_size : 1);
		if (value == NULL)
			return fail(job, "out of memory");
		got = fgetxattr(from, n, value, info.ai_size);
		if (got < 0 || write_attr(to, n + 5, info.ai_type, value, got) < 0) {
			free(value);
			return fail(job, "cannot copy the attribute %s of %s: %s", n + 5, path, strerror(errno));
		}
		free(value);
	}
	return 0;
}

static int copy_file(struct job *job, const char *from, const char *to,
    const struct stat *st, int attributes)
{
	static char buf[64 * 1024];
	int in, out;
	ssize_t n;

	in = open(from, O_RDONLY);
	if (in < 0)
		return fail(job, "cannot open %s: %s", from, strerror(errno));
	/* writable while it is written: the mode comes after */
	out = open(to, O_WRONLY | O_CREAT | O_TRUNC, (st->st_mode & 07777) | S_IWUSR);
	if (out < 0) {
		close(in);
		return fail(job, "cannot make %s: %s", to, strerror(errno));
	}
	while ((n = read(in, buf, sizeof(buf))) > 0) {
		if (write(out, buf, n) != n) {
			n = -1;
			break;
		}
	}
	if (n < 0) {
		fail(job, "cannot copy %s: %s", from, strerror(errno));
		close(in);
		close(out);
		return -1;
	}
	if (attributes && copy_attributes(job, in, out, from) < 0) {
		close(in);
		close(out);
		return -1;
	}
	close(in);
	if (close(out) < 0)
		return fail(job, "cannot write %s: %s", to, strerror(errno));
	return 0;
}

static void copy_times(const char *to, const struct stat *st)
{
	struct timespec ts[2];

	ts[0] = st->st_atim;
	ts[1] = st->st_mtim;
	utimensat(AT_FDCWD, to, ts, AT_SYMLINK_NOFOLLOW);
}

/*
 * Copies the directory from into the directory to, which exists. Only what is
 * on the same file system as from is copied: a volume mounted inside is not.
 * With count set, only counts the files.
 */
static int copy_tree(struct job *job, const char *from, const char *to,
    dev_t dev, int attributes, int count, int lo, int hi)
{
	DIR *dir;
	struct dirent *de;
	char src[1024], dst[1024];
	int err = 0;

	dir = opendir(from);
	if (dir == NULL)
		return fail(job, "cannot read %s: %s", from, strerror(errno));
	while (err == 0 && (de = readdir(dir)) != NULL) {
		struct stat st;

		if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0)
			continue;
		if (snprintf(src, sizeof(src), "%s/%s", from, de->d_name) >= (int)sizeof(src) ||
		    snprintf(dst, sizeof(dst), "%s/%s", to, de->d_name) >= (int)sizeof(dst)) {
			errno = ENAMETOOLONG;
			err = fail(job, "the name %s/%s is too long", from, de->d_name);
			break;
		}
		if (lstat(src, &st) < 0) {
			err = fail(job, "cannot read %s: %s", src, strerror(errno));
			break;
		}
		if (st.st_dev != dev)
			continue;
		if (count) {
			job->files++;
			if (S_ISDIR(st.st_mode))
				err = copy_tree(job, src, dst, dev, attributes, 1, lo, hi);
			continue;
		}
		if (S_ISDIR(st.st_mode)) {
			if (mkdir(dst, st.st_mode & 07777) < 0 && errno != EEXIST) {
				err = fail(job, "cannot make %s: %s", dst, strerror(errno));
				break;
			}
			if (attributes) {
				int a = open(src, O_RDONLY | O_DIRECTORY);
				int b = open(dst, O_RDONLY | O_DIRECTORY);

				if (a >= 0 && b >= 0)
					err = copy_attributes(job, a, b, src);
				if (a >= 0)
					close(a);
				if (b >= 0)
					close(b);
			}
			if (err == 0)
				err = copy_tree(job, src, dst, dev, attributes, 0, lo, hi);
		} else if (S_ISLNK(st.st_mode)) {
			char target[1024];
			ssize_t n = readlink(src, target, sizeof(target) - 1);

			if (n < 0) {
				err = fail(job, "cannot read the link %s: %s", src, strerror(errno));
				break;
			}
			target[n] = '\0';
			if (symlink(target, dst) < 0)
				err = fail(job, "cannot make the link %s: %s", dst, strerror(errno));
		} else if (S_ISREG(st.st_mode)) {
			err = copy_file(job, src, dst, &st, attributes);
		} else {
			continue;	/* nothing else is kept on a disk of ours */
		}
		if (err == 0) {
			/* the boot partition is FAT, which keeps no owners or modes */
			if (attributes) {
				if (!S_ISLNK(st.st_mode))
					chmod(dst, st.st_mode & 07777);
				lchown(dst, st.st_uid, st.st_gid);
			}
			copy_times(dst, &st);
			job->copied++;
			if (job->files > 0 && job->copied <= job->files) {
				int percent = lo + (int)((long long)(hi - lo) * job->copied / job->files);

				if (percent != job->percent)
					tell(job, "Copying the system", percent);
			}
		}
	}
	closedir(dir);
	return err;
}

/* the indexes of the source volume, so that the copies of the files are in them */
static int copy_indexes(struct job *job, const char *from, const char *to)
{
	char names[4096];
	int len;
	char *n;

	len = list_indexes(from, names, sizeof(names));
	if (len < 0)
		return errno == ENOTSUP || errno == ENOSYS ? 0 : fail(job, "cannot list the indexes of %s: %s", from, strerror(errno));
	for (n = names; n < names + len; n += strlen(n) + 1) {
		struct attr_info info;

		if (stat_index(from, n, &info) < 0 || create_index(to, n, info.ai_type) < 0)
			return fail(job, "cannot copy the index %s: %s", n, strerror(errno));
	}
	return 0;
}

/* --- the boot loader ------------------------------------------------------ */

/* limine.conf names the root by the disk's identifier: the new one */
static int set_root_id(struct job *job, const char *conf, uint32_t id)
{
	static char text[16384];
	char hex[9];
	ssize_t len;
	char *p;
	int fd;
	int found = 0;

	fd = open(conf, O_RDWR);
	if (fd < 0)
		return fail(job, "cannot open %s: %s", conf, strerror(errno));
	len = read(fd, text, sizeof(text) - 1);
	if (len < 0 || len == sizeof(text) - 1) {
		close(fd);
		return fail(job, "cannot read %s", conf);
	}
	text[len] = '\0';
	snprintf(hex, sizeof(hex), "%08x", id);
	for (p = text; (p = strstr(p, "PARTUUID=")) != NULL; p += 9) {
		if (strlen(p + 9) >= 8) {
			memcpy(p + 9, hex, 8);
			found = 1;
		}
	}
	if (!found) {
		close(fd);
		errno = EINVAL;
		return fail(job, "%s names no root by PARTUUID=", conf);
	}
	if (pwrite(fd, text, len, 0) != len) {
		close(fd);
		return fail(job, "cannot write %s: %s", conf, strerror(errno));
	}
	close(fd);
	return 0;
}

static int run_limine(struct job *job, const char *limine, const char *disk)
{
	pid_t pid;
	int status;

	pid = fork();
	if (pid < 0)
		return fail(job, "cannot start %s: %s", limine, strerror(errno));
	if (pid == 0) {
		int null = open("/dev/null", O_WRONLY);

		if (null >= 0) {
			dup2(null, 1);
			close(null);
		}
		execl(limine, limine, "bios-install", "--quiet", disk, (char *)NULL);
		_exit(127);
	}
	if (waitpid(pid, &status, 0) < 0)
		return fail(job, "%s: %s", limine, strerror(errno));
	if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
		errno = EIO;
		return fail(job, "%s bios-install %s failed (status %d)", limine, disk, status);
	}
	return 0;
}

/* --- all of it ------------------------------------------------------------ */

int install_system(const char *disk, const struct install_source *source,
    install_progress_t *progress, void *data, char *error, unsigned long size)
{
	struct job job = { progress, data, error, size, 0, 0, -1 };
	char boot[256], root[256], conf[256];
	struct stat st;
	uint32_t id;
	int mounted = 0;
	int err;

	if (error != NULL && size > 0)
		error[0] = '\0';
	if (partition_path(disk, 0, boot, sizeof(boot)) < 0 ||
	    partition_path(disk, 1, root, sizeof(root)) < 0) {
		errno = EINVAL;
		return fail(&job, "%s is not the raw device of a disk", disk);
	}
	if (stat(source->root, &st) < 0)
		return fail(&job, "no system at %s: %s", source->root, strerror(errno));
	if (access(source->limine, X_OK) < 0)
		return fail(&job, "no boot loader installer %s: %s", source->limine, strerror(errno));

	tell(&job, "Making the partitions", 0);
	if (write_partitions(&job, disk, &id) < 0)
		return -1;

	tell(&job, "Formatting", 5);
	if (initialize_fs(boot, "fatfs", "SYLBOOT", NULL, 0) < 0)
		return fail(&job, "cannot format %s: %s", boot, strerror(errno));
	if (initialize_fs(root, "afs", "Syllable", NULL, 0) < 0)
		return fail(&job, "cannot format %s: %s", root, strerror(errno));

	err = -1;
	if ((mkdir(MNT_SRC_BOOT, 0755) < 0 && errno != EEXIST) ||
	    (mkdir(MNT_BOOT, 0755) < 0 && errno != EEXIST) ||
	    (mkdir(MNT_ROOT, 0755) < 0 && errno != EEXIST)) {
		fail(&job, "cannot make a mount point in /tmp: %s", strerror(errno));
		goto out;
	}
	if (mount(source->boot, MNT_SRC_BOOT, "fatfs", MS_RDONLY, NULL) < 0) {
		fail(&job, "cannot mount %s: %s", source->boot, strerror(errno));
		goto out;
	}
	mounted |= 1;
	if (mount(boot, MNT_BOOT, "fatfs", 0, NULL) < 0) {
		fail(&job, "cannot mount %s: %s", boot, strerror(errno));
		goto out;
	}
	mounted |= 2;
	if (mount(root, MNT_ROOT, "afs", 0, NULL) < 0) {
		fail(&job, "cannot mount %s: %s", root, strerror(errno));
		goto out;
	}
	mounted |= 4;

	tell(&job, "Copying the boot partition", 10);
	if (stat(MNT_SRC_BOOT, &st) < 0 ||
	    copy_tree(&job, MNT_SRC_BOOT, MNT_BOOT, st.st_dev, 0, 0, 10, 10) < 0)
		goto out;
	snprintf(conf, sizeof(conf), "%s/limine.conf", MNT_BOOT);
	if (set_root_id(&job, conf, id) < 0)
		goto out;

	tell(&job, "Copying the system", 15);
	job.files = 0;
	job.copied = 0;
	if (stat(source->root, &st) < 0 ||
	    copy_indexes(&job, source->root, MNT_ROOT) < 0 ||
	    copy_tree(&job, source->root, MNT_ROOT, st.st_dev, 1, 1, 0, 0) < 0 ||
	    copy_tree(&job, source->root, MNT_ROOT, st.st_dev, 1, 0, 15, 90) < 0)
		goto out;
	err = 0;
out:
	if (mounted & 4 && umount(MNT_ROOT) < 0 && err == 0)
		err = fail(&job, "cannot unmount %s: %s", MNT_ROOT, strerror(errno));
	if (mounted & 2 && umount(MNT_BOOT) < 0 && err == 0)
		err = fail(&job, "cannot unmount %s: %s", MNT_BOOT, strerror(errno));
	if (mounted & 1)
		umount(MNT_SRC_BOOT);
	rmdir(MNT_SRC_BOOT);
	rmdir(MNT_BOOT);
	rmdir(MNT_ROOT);
	if (err < 0)
		return -1;

	tell(&job, "Installing the boot loader", 95);
	if (run_limine(&job, source->limine, disk) < 0)
		return -1;
	tell(&job, "Done", 100);
	return 0;
}
