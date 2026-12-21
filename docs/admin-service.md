# The admin service

Decided by the owner on 2026-12-20. Built on 2026-12-21, with the tasks of the
pages Date & Time, Users and Network of the settings; what is left is item 187
of the [open items](open-items.md).

## Why

The kernel checks the rights to a file as Linux does (item 167), so much of
what a desktop changes is for the super user alone: the clock and the time
zone, the users and their passwords, the network, mounting disks, and later
installing the system and packages. The settings and the other programs of the
desktop run as the user who logged in. 0.6.7 did not need a way for them to get
those rights: its kernel only answered `access()`, and the user of the desktop
was usually root. Its programs looked at `getuid()` and disabled what root
alone could change.

## What was decided (owner, 2026-12-20)

- **One service, running as root, does these tasks for the programs.** No
  program with a window runs as root. The other ways were a set-user-ID helper
  for each task, which spreads root's code and its checks over many programs,
  and a second Settings started as root, which runs a whole graphical program
  with root's rights.
- **The user types their own password**, and must be in the group `wheel`, as
  on macOS, Ubuntu and Fedora. Nobody has to know root's password for the
  desktop. The user `syllable` of the image is in `wheel`, and so is the first
  user that the installer makes.

## How it works

**Started when it is needed.** `init` makes the socket `/run/admin`, which
everyone may connect to, and listens on it, in the same wait as for its
programs, without polling. At the first connection it starts
`/usr/libexec/admind` as root, with the socket as its file 3. The service
takes all connections, 16 at a time, until it has had none for a minute, and
then ends; `init` listens again. A user who is no administrator, who may only
change their own password, has one connection at a time, closed after its
answer or after five seconds without a request, so that such a user cannot
take the places of the administrators' programs. Nothing runs while nobody
asks. When the service fails three times within seconds of its start, `init`
closes the socket and says so in the log, so that it does not start it again
and again.

**Who asks.** Message ports cannot be used: any program can send to any port,
and a message does not say who sent it (item 167). A local socket does: the
service asks the kernel for the user at the other end (`SO_PEERCRED`).

**The proof.** Before its first task, a connection gives the user's password,
which the service checks against `/etc/shadow`, together with the user's
membership of `wheel` (group 10). Root needs no proof. The proof holds for the
connection: a window of the settings keeps one connection while it is open,
so it asks once. A wrong password is answered after a pause of two seconds.

**The tasks.** Each one is a fixed request with arguments that the service
checks: no shell commands, and no paths that the caller chooses where the task
is not about a path. Each task done goes to the system log, with the name of
the user. The tasks are those of three pages. Date & Time:

- the date and the time, in microseconds since 1970, which the service gives
  the kernel (`clock_settime`) and the battery-backed clock
  (`/dev/misc/rtc`, the driver `drivers/misc/rtc`, which only root may set);
  that clock holds the years 1970 to 2069, and a time outside them is
  refused; when the clock cannot be set, the time of the system still is,
  and the log says so;
- the time zone: the name of a file in `/usr/share/zoneinfo` that is a zone
  file, without `..` and with at most one directory, to which a new link
  `/etc/localtime` is made and renamed over the old one.

Users (`system/sys/init/accounts.c`):

- a new user, with a login, a name, a password and whether they are an
  administrator; a user's name and whether they are an administrator; a user's
  password; deleting a user;
- one's own password, with the old one. This is the one task that everybody
  may do, and that needs no proof before it.

A login has up to 31 small letters, digits, `-` and `_` and begins with a
letter; a name has no colon and no control characters; a password is not
empty. An administrator is who is in the list of the group `wheel`. One whose
password works always stays, and nobody deletes themselves. Of root and the
system's own users only the password can be changed, and only root's: the
others have none. A new user has a number and a group of their own, from 1000
on. Their home, which `init` makes at their first login, stays when they are
deleted, and its number is not given to anybody else: only a new user with the
same login has it again, with the files. Each of `/etc/passwd`, `/etc/shadow`
and `/etc/group` is written anew beside the old one, to the disk, and renamed
over it, with the other lines as they were, so that a power cut leaves the old
file or the new one. A user is there with the entry in `/etc/passwd`, which is
written last, so a change that was cut off between the files can be done
again.

Network (`system/sys/init/network.c`):

- a network card: whether it is used, and whether it gets its address from the
  network or has a fixed one, with its network mask and gateway. The service
  takes the card out of use with `ifdown`, writes its part of
  `/etc/network/interfaces`, and puts it in use with `ifup`; when the file
  cannot be written the card goes on with what it had. An address, a mask or a
  gateway that a computer cannot have is refused before that, and so is the
  loopback interface;
- the name of the computer, up to 63 letters, digits and `-`: in
  `/etc/hostname`, on the line of `127.0.0.1` in `/etc/hosts`, and in the
  kernel at once;
- up to three name servers and a domain, which become `/etc/resolv.conf`; or
  none, and then that is a link to `/run/resolv.conf` again, which the DHCP
  client writes.

Others come with the programs that need them: mounting disks, the installer
and the packages.

**The requests** are fixed structures in C, of one size for every task
(`system/sys/init/admin.h`): the task, a number, a time, a login of 32 bytes
and two texts of 256. The answer is 0 or an error number: `EPERM` for a user
who is no administrator, `EACCES` for a wrong password or a task without the
proof, `EINVAL` for an argument that is not right, and for the users `EEXIST`
for a login that is in use, `ENOENT` for one that is not there and `EBUSY`
when no administrator would stay. The design first had `os::Message`s, flattened as
between the programs and the application server; but `Message::Unflatten()`
believes the sizes that the data gives (item 188), which a service of root's
must not. So the service is a small program in C (`system/sys/init/admind.c`),
without libsyllable, linked statically as `init` is.

**In libsyllable** `os::Admin` (`util/admin.h`) connects to the service and
sends the requests; its functions wait for the answer, one request at a time
on a connection. A copy of an `os::Admin` shares the connection and its proof.
`os::AdminDialog` (`gui/admindialog.h`), the same for all programs, asks for
the password in the program's language; it keeps a copy of the `os::Admin`
and, when it closes, sends a message that says whether the user proved who
they are, so a page opens one dialog at a time.

**What the user sees.** A page for the system shows its values to everyone.
Apply, or in Users the button of the window for one user, asks for the password
once for each window of the settings. A user who is not in `wheel` is told that
only an administrator may change it, or finds the buttons disabled.

**Tests.** `admin_test` asks the service as `syllable`, with a wrong password,
without a proof and with the right one, as a user who is not in `wheel` and as
root, with names of zones that are none and times that the clock cannot keep;
it holds a connection as a user who is not in `wheel`, and leaves while a
wrong password waits for its answer; it adds, changes and deletes users, with
logins and names that cannot be used, and looks at the three files; and it has
the service end and start again. `settings_test` uses the page Date & Time,
its window for the password and the page's Default. `users_test` adds a user
on the page Users, who logs in and changes their password, and deletes them.
`network_test` gives the computer and its card other names and addresses on
the page Network, and `admin_test` tries what the service has to refuse there.
`time_test` has the kernel set the time and the battery-backed clock.

## Not part of it

Rules for each task in files, as Linux's polkit has; asking from another
machine; another user's password than the user's own. Full support for several
users is a planned feature ([planned-features.md](planned-features.md)).
