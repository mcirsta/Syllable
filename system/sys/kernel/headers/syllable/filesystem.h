#ifndef _SYLLABLE_FILESYSTEM_H
#define _SYLLABLE_FILESYSTEM_H
/* One of the kernel's headers for programs (kernel/headers): the types and
 * constants are the kernel's own, said once, for the kernel and the C library
 * both; the functions are the C library's (musl, src/syllable), so the kernel
 * does not see them. */

/* Calls of the Syllable kernel for file systems that Linux does not have. */

#ifdef __cplusplus
extern "C" {
#endif

/* Makes an empty file system of the kind __fs, named __name, on the device
 * __dev. The driver of the file system does it, in the kernel. */
#ifndef __KERNEL__
int initialize_fs(const char *__dev, const char *__fs, const char *__name, void *__args, int __len);
#endif

/* Attributes of a file: named values beside its data, each with a type.
 * Linux's extended attributes (<sys/xattr.h>) are the same attributes,
 * "user.NAME" there for NAME here, as bytes: written that way an attribute
 * keeps the type it has, and a new one is ATTR_TYPE_NONE. */
enum {
	ATTR_TYPE_NONE,		/* bytes */
	ATTR_TYPE_INT32,
	ATTR_TYPE_INT64,
	ATTR_TYPE_FLOAT,
	ATTR_TYPE_DOUBLE,
	ATTR_TYPE_STRING,	/* UTF-8, without a zero at its end */
	ATTR_TYPE_COUNT
};

struct attr_info {
	long long ai_size;
	int ai_type;
};

/* The size and the type of the attribute __name of the open file __fd. */
#ifndef __KERNEL__
int stat_attr(int __fd, const char *__name, struct attr_info *__info);
#endif

/* Writes the whole value of the attribute __name with the type __type. */
#ifndef __KERNEL__
int write_attr(int __fd, const char *__name, int __type, const void *__value, unsigned long __size);
#endif

/* An index of a volume holds the values that the attribute of its name
 * has in the files of the volume, for those written while it is there.
 * __volume is any path on the volume. */

/* Makes the index of the attributes __name of the type __type. */
#ifndef __KERNEL__
int create_index(const char *__volume, const char *__name, int __type);
int remove_index(const char *__volume, const char *__name);
#endif

/* The type of the attributes that the index __name is of, and its size. */
#ifndef __KERNEL__
int stat_index(const char *__volume, const char *__name, struct attr_info *__info);
#endif

/* The names of the indexes, each with its zero, as listxattr() gives the
 * names of attributes. */
#ifndef __KERNEL__
int list_indexes(const char *__volume, char *__list, unsigned long __size);
#endif

/* A query finds the files of a volume by their attributes. It is a list of
 * terms, each an attribute compared with a value. The terms up to the next
 * one with qt_or set are a group, and a file is found when every term of
 * one group holds for it. Each group needs a term, not QUERY_NE, whose
 * attribute has an index of the value's type: the files come from there. */
enum { QUERY_EQ, QUERY_NE, QUERY_LT, QUERY_LE, QUERY_GT, QUERY_GE };

#define QUERY_MAX_TERMS 16

struct query_term {
	const char *qt_name;	/* the attribute */
	const void *qt_value;	/* what it is compared with */
	int qt_size;		/* size of qt_value */
	int qt_type;		/* ATTR_TYPE_*: holds for attributes of this type only, but for int32 and int64 */
	int qt_op;		/* QUERY_* */
	int qt_or;		/* not 0: the first term of a group */
};

/* Where a query is: all zero before the first call. */
struct query_cursor {
	int qc_group;
	int qc_key_size;
	char qc_key[256];
};

/* Writes the paths of the files that the query finds to __buf, each with
 * its zero, as many as fit, and returns their size: 0 when there are no
 * more. Call it again with the same __cursor for the next ones. */
#ifndef __KERNEL__
int query(const char *__volume, const struct query_term *__terms, int __count, struct query_cursor *__cursor, char *__buf, unsigned long __size);
#endif

/* The volumes that are mounted. get_mount_point() writes the path of the
 * __index'th, from 0, to __buf. */
#ifndef __KERNEL__
/* The full path of the directory __fd is open on, in __buf, with its zero.
 * Returns the length of the path. */
int get_directory_path(int __fd, char *__buf, int __len);
int get_mount_point_count(void);
int get_mount_point(int __index, char *__buf, int __len);
#endif

/* What get_fs_info() tells of the volume an open file is on. The types are
 * the kernel's, not those of <sys/stat.h>. */
#define FS_IS_READONLY		0x00000001
#define FS_IS_REMOVABLE		0x00000002
#define FS_IS_PERSISTENT	0x00000004	/* kept across a restart */
#define FS_IS_SHARED		0x00000008	/* a network file system */
#define FS_IS_BLOCKBASED	0x00000010	/* on a block device */
#define FS_CAN_MOUNT		0x00000020
#define FS_HAS_MIME		0x00010000
#define FS_HAS_ATTR		0x00020000	/* attributes */
#define FS_HAS_QUERY		0x00040000	/* indexes and query() */

typedef struct {
	int fi_dev;
	long long fi_root;			/* the inode of its root */
	unsigned int fi_flags;			/* FS_* */
	int fi_block_size;
	int fi_io_size;
	long long fi_total_blocks;
	long long fi_free_blocks;
	long long fi_free_user_blocks;
	long long fi_total_inodes;		/* -1 if made as needed */
	long long fi_free_inodes;
	char fi_device_path[1024];
	char fi_mount_args[1024];
	char fi_volume_name[256];
	char fi_driver_name[64];
} fs_info;

#ifndef __KERNEL__
int get_fs_info(int __fd, fs_info *__info);
#endif

/* Node monitors: the kernel sends a message to a port when a file or a
 * directory changes, with the code M_NODE_MONITOR and a NodeWatchEvent_s,
 * which the name and the path follow. */
#include <syllable/messages.h>	/* M_NODE_MONITOR */

enum {
	NWATCH_NAME = 0x0001,		/* created, deleted, moved */
	NWATCH_STAT = 0x0002,
	NWATCH_ATTR = 0x0004,
	NWATCH_DIR = 0x0008,		/* what is in a directory */
	NWATCH_ALL = 0x000f,
	NWATCH_FULL_DST_PATH = 0x0010,
	NWATCH_MOUNT = 0x0100,
	NWATCH_WORLD = 0x0200
};

enum {
	NWEVENT_CREATED = 1,
	NWEVENT_DELETED,
	NWEVENT_MOVED,
	NWEVENT_STAT_CHANGED,
	NWEVENT_ATTR_WRITTEN,
	NWEVENT_ATTR_DELETED,
	NWEVENT_FS_MOUNTED,
	NWEVENT_FS_UNMOUNTED
};

enum {
	NWPATH_NONE,
	NWPATH_OLD,
	NWPATH_NEW
};

typedef struct {
	int nw_nTotalSize;
	int nw_nEvent;			/* NWEVENT_* */
	int nw_nWhichPath;		/* NWPATH_* */
	int nw_nMonitor;
	void *nw_pUserData;
	int nw_nDevice;
	long long nw_nNode;
	long long nw_nOldDir;
	long long nw_nNewDir;
	int nw_nNameLen;
	int nw_nPathLen;
} NodeWatchEvent_s;

#define NWE_NAME(event) ((char *)((event) + 1))
#define NWE_PATH(event) (NWE_NAME(event) + (event)->nw_nNameLen)

/* Watches the open file __fd: events go to the port __port, with __data.
 * Returns the monitor, which lasts after __fd is closed. */
#ifndef __KERNEL__
int watch_node(int __fd, int __port, unsigned int __flags, void *__data);
int delete_node_monitor(int __monitor);
#endif

#ifdef __cplusplus
}
#endif

#endif
