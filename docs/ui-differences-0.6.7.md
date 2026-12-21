# The desktop of 0.6.7 and ours: the differences

Looked at on 2026-12-16 with both running side by side in QEMU: the released 0.6.7 from its own disk, and our image. The rule (owner, 2026-12-16): the look of 0.6.7 is the default, its fonts included, and what got lost without a reason is put back. A difference that makes something better may stay. So whoever changes something that can be seen compares it with the release before and after, and writes a difference that stays into this list.

Our screen is 1280 x 800 with 32 bits a pixel, the release's 800 x 600 with 16, so that its colours are rounded; places and sizes were compared, not the last bits of a colour.

## The same

The frame of the windows and its buttons, all colours, the fonts and every width of a text, the picture on the desktop and the one behind the login, the box of the login, the bar and the menu of the dock, the windows About and Quit, the file browser with its bar, menus and three views, the windows for information, a new name and a new folder, the window to open a file, the terminal, buttons, lists, sliders, tabs and menus.

## Better, and meant to stay

- **Waiting.** The menu of the dock is there at once. The first icons of a folder are there after 0.1 s instead of 0.8 s.
- **Login.** The first user is selected and the password can be typed at once. The time has no seconds, so that the window sleeps for a minute.
- **Clock.** The clock in the dock has no seconds at first, for the same reason; its settings have them.
- **Keyboard.** A menu bar gives the keyboard back after it was used. The window for a new name has the name selected. A list that is used with the keys says what is selected.
- **File browser.** It keeps its place when the folder changes. What is refused is said with the reason. Copying, moving and deleting ask what to do when something fails.
- **Window to open a file.** A name can be typed, and one that does not exist is said.
- **Titles.** A title that is too long is cut at the right place.
- **Text fields.** White is white at 32 bits a pixel; the release's had a touch of green there, which could not be seen at 16.
- **Copying.** The window that shows how far a copy is has one grey. The release had one for the window and another for the texts in it.
- **Image viewer.** Its window is 640 x 480 instead of 300 x 275 and fits the picture into it. The release showed the corner of a picture at its full size. The title has the name of the file.
- **Terminal.** Copy and paste are in its menu.
- **Date and time.** The page sets the date and the time, which the release only showed, and they go to the battery-backed clock too; the release's Apply changed the time zone alone. Nine of its 71 zones were wrong and 16 had no place on the map; they are right now. The user's own password is asked once for the window, through the admin service; the release's program could change the zone only for root.
- **Users.** A check box makes a user an administrator, where the release had a page for the groups that could make them but put nobody in them. Each change is made at once, and asks for the user's own password the first time; the release's program could change something only for root. Everybody can change their own password there. The login and the number of a user cannot be changed, the system's own users are not shown, and nobody is logged in without a password (owner).
- **Network.** The list also shows the address that each card has now, or that it still asks for one, and follows it by itself. The domain and the name servers are those that the network says until a box is cleared; in the release the user typed them in. A card is turned on and off with a box instead of a button that changes its name, and its window says at once when an address cannot be right; the release checked only that it was one. The gateway may be left out. A change needs the user's own password; the release's program could change something only for root, and asked root after a start when the cards had changed.
- **Settings.** One program in place of 16 (owner). The colours are chosen with the colour wheel of the library instead of three sliders with numbers; the sliders of the mouse and the keyboard show their values.
- **Screen.** When the resolution gets smaller, every window comes in as far as it fits, where the release moved only those that were almost gone, and a maximized one stays as large as the screen. The settings ask once, after the change, whether it can be seen; the release also warned before it.
- **File types.** The programs that say themselves that they open a type are in its list too, so that one of them can be chosen. A type that the system knows cannot be removed, and Default gives it back as it was.
- **Text editor.** It has no line of tabs while one file is open, unless that is chosen in its menu. A file that is no text is refused; the release opened it up to its first zero byte, and lost the rest when it was saved. The line ends of DOS are kept when a file is saved, where the release took them out. When a file cannot be read or saved the reason is said. The Tab key goes through its line to search and replace.
- **System monitor.** The processes have a column with how much of a processor each one uses, and can be sorted by it. The threads that run when there is nothing to do are not shown, as they are always there. The drives have the volumes that have a size, not `/dev` and the like.
- **Language.** Only languages are offered in which there are texts: ten, where the release had 37. The page says when a program has the new language.

## Not there

- **One click.** The release was delivered with "Use single-click interface" switched on for its one user, though the program's own default is off; a double click then opened two windows. Ours needs a double click; the setting is in Settings, Desktop.
- **Icons on the desktop:** Applications and Disks, with which disks were mounted (item 171), and Documentation, Audio Player, Media Player, Media Settings, Volume, Web Browser and the Welcome pages, whose programs and files are not on the image.
- **Dock:** 12 of its 13 plugins, of which the release showed the camera, the meters of processor, memory and disk, the battery and the field for an address (item 161).
- **Settings:** the entries for Login, Media, Mixer and Printers, the choice of the window frame, and saved schemes of colours (item 177).
- **Screen:** all desktops have the same resolution (owner, 2026-12-17), where the release could give each one its own. The colour depth and the refresh rate cannot be chosen, as our drivers have one of each (item 177).
- **Home directory:** Bookmarks is not made, as there is no browser (item 178).
- **System monitor:** the temperatures, fans and voltages, and the name of what a thread waits for (item 184).
- **Terminal:** the prompt does not name the user, the machine and the directory, and the title of the window does not follow it (item 178).
- **Login:** pictures of the users (item 165). The keymaps have the names of their files, such as `American-international`.
- **Formats of pictures:** only PNG and JPEG (item 105).

## Not compared

The windows for printers and disks, whose programs are not ported; the texts in other languages; a screen of 16 bits on ours; the dock at the other three edges of the screen.
