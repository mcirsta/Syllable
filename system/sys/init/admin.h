/*
 * The admin service, which does tasks with root's rights for the programs
 * of the users (docs/admin-service.md, init/admind.c): what a program sends
 * to it on the socket ADMIN_SOCKET, a struct admin_request for each task,
 * and what it answers, a struct admin_reply. libsyllable's os::Admin sends
 * them for the programs.
 */
#ifndef _ADMIN_H
#define _ADMIN_H

#include <stdint.h>

#define ADMIN_SOCKET	"/run/admin"
#define ADMIN_GROUP	"wheel"		/* the administrators: those in it and root */
#define ADMIN_NAME	32		/* of a user, with the 0 */
#define ADMIN_TEXT	256

enum
{
	/* ar_zText: the user's own password, which proves who they are for
	 * the tasks that follow on the connection. Root needs no proof. */
	ADMIN_PROVE = 1,
	/* ar_nTime: the time of day, in microseconds since 1970-01-01 UTC,
	 * for the system and the battery-backed clock, 1970 to 2069 */
	ADMIN_SET_TIME,
	/* ar_zText: the name of a time zone in /usr/share/zoneinfo, such as
	 * "Europe/Berlin", which /etc/localtime is made to point to */
	ADMIN_SET_TIME_ZONE,
	/* A new user. ar_zName: the login name; ar_zText: the full name;
	 * ar_zNew: the password; ar_nValue: whether they are an administrator */
	ADMIN_ADD_USER,
	/* ar_zName: who; ar_zText and ar_nValue as for a new user */
	ADMIN_EDIT_USER,
	/* ar_zName: who, but for the user who asks. Their files stay. */
	ADMIN_DELETE_USER,
	/* ar_zName: who, root too; ar_zNew: the new password */
	ADMIN_SET_PASSWORD,
	/* The user's own password, for everyone, without a proof before it.
	 * ar_zText: the one they have; ar_zNew: the new one */
	ADMIN_CHANGE_PASSWORD
};

struct admin_request
{
	int32_t ar_nTask;
	int32_t ar_nValue;
	int64_t ar_nTime;
	char ar_zName[ADMIN_NAME];	/* each ends with a 0 */
	char ar_zText[ADMIN_TEXT];
	char ar_zNew[ADMIN_TEXT];
};

/* ar_nError is 0 when the task was done, else an errno value: EPERM when the
 * user is no administrator, EACCES for a wrong password or a task without
 * the proof, EINVAL for an argument that is not right; for the users also
 * EEXIST, ENOENT, and EBUSY for the user who asks and for the last
 * administrator. */
struct admin_reply
{
	int32_t ar_nError;
};

#endif
