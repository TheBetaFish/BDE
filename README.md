# BDE

The desktop environment of [bryairBSD](https://github.com/TheBetaFish/bryairBSD), written
from scratch in C and released under the Zero Clause BSD license (0BSD): do
what you like with it, no conditions.

The graphics card draws it, by Vulkan, and where there's none that can be used,
the processor does. It doesn't need OpenGL, X, libwayland or any library beyond
the system's own, and all of the following is this project's own code:

- windows with shadows and animations, which can be moved, resized, snapped to
  halves and quarters of the screen, maximized, minimized and kept above others
- the bar, a menu with search, and menus on the right mouse button that fit what
  was clicked: the background, a title, the bar, a file, a text
- eight backgrounds, drawn to fit any screen, or a PNG or JPEG of your own;
  the planet turns, with asteroids and a moon around it
- Wi-Fi: a list of the networks in the bar, passwords, and the networks it knows
- sound: how loud it is, in the bar and by the keyboard's keys, and where it goes
- the typeface, plain and straight, sharp at every size, with the letters of the
  languages written in Latin, Greek and Cyrillic. It's also made into font
  files, Bryair Sans and Bryair Mono, for all other programs.
- the apps: a terminal that programs treat as an xterm, Files with a trash, a
  text editor, Paint, a picture viewer, a calculator, a system monitor, Mines
  and the settings
- a Wayland server, so that programs made for Linux desktops open in it:
  browsers, and what's made with GTK or Qt. Those that are installed are in the
  menu.
- a display protocol of its own, so that any other program can open windows here
  too, with a small C library for it, and a clock, a task list and a snake game
  that use it

It's at an early stage. See "What's missing" below.

## Trying it

    git clone https://github.com/TheBetaFish/BDE.git && cd BDE

On Linux it opens as a window on your own Wayland desktop. You need a C
compiler and make, and nothing else. It uses the graphics card if the system's
Vulkan is there (`libvulkan.so.1`, and the card's driver):

    make && ./bryair-desktop

`-s 1600x900` gives it another size.

[bryairBSD](https://github.com/TheBetaFish/bryairBSD)'s disk image has it, and starts
with it. Built by hand, it takes over the console that it's started from:

    make && ./bryair-desktop

Started like this it has to be root, because only root may read the mouse and the
keyboard. The console has to show pictures and not only text. With UEFI it
always does. With BIOS it does in bryairBSD's image, but not in a plain FreeBSD.

## Accounts

`bryair-desktop -l` is what bryairBSD starts. The first time, it asks for your name
and a password and makes an account. After that it's the login screen. The desktop
then runs as you and not as root. A small part stays root: it checks passwords,
hands over the mouse and the keyboard, shuts down, and ends everything that you
started when you log out.

Super+L locks the screen. Settings, Accounts changes your password and adds more
people, who each have their own files and settings. Someone who "can change the
system" can become root with `su` in a terminal. root's password is the first
account's.

## Wi-Fi and sound

On bryairBSD, the sign next to the clock has the networks that are there. A network
that was joined once is joined again by itself. `wpa_supplicant` does the encryption,
and keeps the passwords where only root can read them. Networks with a user's name
and a password of its own, as companies have, can't be joined yet, and neither can
those that only have WPA3. A card may need firmware that isn't free: Settings,
Network gets it, over a cable.

The speaker has the volume, and the wheel changes it, too. Settings, Sound chooses
between speakers and headphones, plays a sound to try them, and has the microphone.

In the window on Linux, the desktop around it does all this, so neither is there.

## Keyboards, time, screens, USB sticks and updates

The very first start asks for the keyboard and the time zone, and Settings has both.
There are 35 keyboards, with their accents. With two of them, a sign in the bar says
which one it is, and Super+Space or a click changes it.

Several screens stand side by side, and one that's plugged in is used at once.
Settings, Screens has their sizes, which one has the bar, and what's left of what. If a
new size shows nothing, just wait: after 15 seconds it's the old one again. All this
needs a driver for the graphics card. Without one there's a single screen, and on
bryairBSD its size can change with a restart.

USB sticks open when they're plugged in, and Files has them at the side, with a button
to eject them. FAT, Linux's ext2 to ext4, and FreeBSD's own work, and so do CDs.

On bryairBSD, Settings, Updates gets newer versions of the system, and can go back to
the one before.

## Making it yours

Right-click the background, or press Super+I. There are light and dark colors,
eight highlight colors, square or round corners, the speed of animations, the
place, size and look of the bar, what's kept in it, the clock, which side a
window's buttons are on, the mouse and the keyboard, and the terminal's colors.
Settings, Look, "Use the graphics card" is there if there's a card to use.

It's all kept in `~/.config/bryair-desktop/settings`, which is plain text.

On bryairBSD, what the desktop and the apps print goes to
`~/.cache/bryair-desktop.log`, since text on the console would draw over the
picture. It begins anew at every start.

## Keys

| Keys | |
| --- | --- |
| Super, Ctrl+Esc | open the menu, then type to search |
| Super+T, Super+E, Super+I | a terminal, the files, the settings |
| Super+Q, Alt+F4 | close the window |
| Super+arrows | left half, right half, maximize, back or minimize |
| Super+L | lock the screen |
| Super+M, Super+D | minimize this window, or all |
| Alt+Tab | the next window |
| Super+drag | move a window from anywhere in it |
| Volume keys | louder, quieter, mute |
| Print Screen | save a picture of the screen in Pictures |
| Ctrl+Shift+C, Ctrl+Shift+V | copy and paste in the terminal |
| Ctrl+Shift+plus, Ctrl+minus | bigger and smaller letters in the terminal |
| F2, Delete, Ctrl+X, C, V | rename, trash, cut, copy, paste in Files |
| Ctrl+L, Ctrl+H | type a path, show hidden files |
| Ctrl+O, S, Z, Y, F | open, save, undo, redo, find in the text editor |
| Ctrl+Alt+F1 to F10 | the other consoles (on bryairBSD) |

When it runs in a window on Linux, the desktop around it may keep some of
these keys for itself.

## Writing an app

Apps are programs of their own that talk to the desktop in the Bryair Display
Protocol. `lib/bde.h` is all that a C or C++ program needs, and tells how to use
it. This is a whole app:

    #include "bde.h"

    int main(void)
    {
        struct bde *b = bde_connect("Hello");
        struct bde_event e;

        if (b == NULL)
            return 1;
        bde_open(b, "Hello", 320, 200, 0);
        while (bde_next(b, &e, -1)) {
            if (e.type == BDE_DRAW) {
                bde_fill(e.image, 0, 0, e.image->w, e.image->h, 0xffffffff);
                bde_text(e.image, 20, 40, "Hello!", 20, 0, 0xff000000);
            } else if (e.type == BDE_CLOSE)
                bde_close(e.window);
        }
        bde_disconnect(b);
        return 0;
    }

Build it, and start it from the desktop's terminal:

    cc -Ilib -o myapp myapp.c lib/libbde.a -lm && ./myapp

`apps/hello.c` has a button, too. `apps/clock.c` and `apps/snake.c` show
animations, menus and keys. `apps/tasks.c` is made of the library's buttons,
fields and lists, and lets the user pick files. For the menu to find an app, it
needs a small `.app` file; [PROTOCOL.md](PROTOCOL.md) describes that, and the
protocol itself, for those who want to use another language.

An app that crashes or hangs doesn't take the desktop with it. An app only gets
the keys and the mouse for its own windows, and can't see what's in others.

## Programs from other desktops

Wayland is a description of what a desktop and its programs say to each other,
like HTTP is one for browsers and websites. Everybody may write their own. This
one is in `src/serve.c` and `src/surfaces.c`, and was written from the
descriptions, without libwayland or parts of another desktop.

Everything that's started here finds it by itself. These have been tried:
Chromium, the demos of GTK 3 and 4, a Qt 5 program, the terminal foot, a Vulkan
program that draws with the processor, and BDE itself in one of its own windows.

Programs that draw with the graphics card can leave their pictures there: they
aren't copied on their way to the screen (`linux-dmabuf`). That's tested with
shared memory in a virtual machine, and needs trying on many more real cards.

What it can: windows, with BDE's frame if they don't draw their own; menus;
parts of windows; mouse, wheel and keys; pointers; copy and paste, also with
BDE's own apps; maximizing, the full screen; asking to close, and ending what
doesn't answer.

What it can't yet: dragging things from one program to another; pasting with the
middle button; touch screens; writing with an input method. It waits for a
picture that the card hasn't finished only if the card's driver says so by
itself (`linux-drm-syncobj` isn't there yet). Programs that only know X11 don't
open at all.

A program can't disturb the others: what it sends is checked, and it only gets
keys that are meant for it. It is disconnected when it breaks the rules.

## What's missing

- programs made for X11
- touchpads that report fingers
- the keys of Chinese, Japanese and Korean, which need a program in between
- screens above each other, and letters that are bigger on one with many pixels
- opening USB sticks with exFAT, as most of those with 64 GB or more have
- networks of companies and those that only have WPA3; Bluetooth
- a volume for each program
- a web browser of its own
- the letters of Chinese, Arabic and many others, and emoji, show as a box

## How it draws

With a graphics card, the screen is a picture on the card. What's in a window or
a menu is still painted by the processor, since that rarely changes, and only
the changed parts of it are sent to the card. Putting it all together, with
shadows, animations and the turning planet, is the card's work. On another
Wayland desktop the finished picture stays on the card, too, if both can use the
same kind of memory. If the card stops working, the processor goes on from
there.

Without another desktop around it, as on bryairBSD, `src/kms.c` shows the picture
with the card's own driver (`/dev/dri`): it hands over the card's memory itself, or
a copy if the driver can't show that, and changes pictures between two frames.
Where there's no driver for the card, the console shows it. `BDE_SCREEN=console` in
the environment always does that. Settings, Look gets the driver on bryairBSD.

`src/gpu.c` has the drawing, and `src/vk.h` what it needs of Vulkan, from
bryairBSD's own headers. `src/shaders/make.sh` makes `src/shaders.h` from the
small programs that run on the card; building BDE doesn't need that.

`BDE_GPU=off` in the environment does without the card. `BDE_GPU=any` also takes
drivers that only pretend to be one, which are much slower than BDE's own
drawing, but good for tests.

Without a graphics card, big things are drawn in bands, by a thread for each of the processor's cores (up
to eight). They're started once, and sleep when there's nothing to do.
`BDE_THREADS=2` in the environment sets another number; the picture is the same
with any.

Either way, only what's different is drawn. When a window is painted again, its picture is
compared with the last one in tiles of 64 by 16 pixels, and only the tiles that
changed go to the screen. With `check on`, a script for the tests has every
picture compared with one that's drawn from scratch.

## What it looks like

Everything follows the logo: a planet of dark glass in a ring of steel. Four
rules make one thing of it, and apps get the same from `libbde`:

- A window is one plate of steel, from its title to its lower edge
  (`plate_draw`, `bde_plate`).
- What's read is set into the plate: lists, texts, fields (`well_draw`,
  `bde_well`).
- What's pressed sticks out of it, and goes in (`raised_draw`, `bde_button`).
- What changes by itself is behind dark glass: the clock, a score, a graph
  (`pane_draw`, `bde_glass`).

A window is as big as what's in it. There's no room that nothing uses.

Icons are things you could pick up, lit from above. `data/icons/draw.py` draws
them, and `data/icons/sheet.py` makes `data/icons.png` from that, with a picture
of its own for each size. Building BDE needs neither of the two.

The planet isn't a video. It's drawn while it turns, and only what changed, and
nothing at all where windows cover it. If the processor has to do that, it still
costs something: about 6% of one core on a screen of 1280x800, 16% on 1920x1080 and 43% on
3840x2160. Settings, Background, "Moving background" turns it off.

## How it's put together

| File | |
| --- | --- |
| `src/desk.c` | windows, input, and putting the picture together |
| `src/shell.c` | the bar, the menus, the calendar |
| `src/gfx.c`, `src/font.c`, `src/png.c`, `src/jpeg.c` | drawing, text, pictures |
| `src/letters.c`, `src/mkfont.c` | the typeface, and what makes font files of it |
| `src/gpu.c`, `src/shaders/` | the same with the graphics card |
| `src/look.c`, `src/ui.c` | icons, pointers, buttons, switches, scrolling |
| `src/wall.c`, `src/space.c` | the backgrounds, the planet that turns |
| `src/settings.c` | what's chosen |
| `src/terminal.c`, `src/files.c`, `src/editor.c`, `src/paint.c`, `src/calculator.c`, `src/monitor.c`, `src/mines.c`, `src/config.c`, `src/small.c` | the apps |
| `src/clients.c`, `src/programs.c` | windows of other programs, and finding them |
| `src/serve.c`, `src/surfaces.c`, `src/keymap.c` | the Wayland server |
| `src/link.c` | sockets, for both protocols |
| `lib/` | the library for apps |
| `apps/` | apps that use it |
| `src/gate.c` | the login screen and the locked screen |
| `src/install.c` | the installer, on bryairBSD's USB stick |
| `src/session.c`, `src/accounts.c` | the part that's root, and the accounts |
| `src/password.c`, `src/hash.c` | whether a password is right. They're the same as in bryairBSD |
| `src/net.c`, `src/key.c`, `src/sound.c`, `src/status.c` | Wi-Fi, sound, and their signs in the bar |
| `src/console.c` | screen, mouse and keyboard on bryairBSD |
| `src/kms.c` | the screen with the graphics card's driver |
| `src/driver.c` | getting that driver |
| `src/screens.c` | which screens there are, and how they stand |
| `src/keys.c`, `src/layouts.c` | keyboards |
| `src/place.c`, `src/pick.c` | the time zone, and lists with a search |
| `src/disks.c`, `src/update.c` | USB sticks, and system updates |
| `src/wayland.c` | a window on another desktop |
| `src/script.c` | no screen: a script does the clicking, for tests |

`make check` runs the tests. With `BDE_GPU=any` in front they run with Vulkan,
and `CARD=1 BDE_GPU=any sh tests/way.sh` has programs share pictures like from a
graphics card.

All code here has to be 0BSD, and is written from specifications, manual pages
and system headers, not from other programs' code.
