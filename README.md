# BDE

The desktop environment of [bryairBSD](https://github.com/TheBetaFish/bryairBSD), written
from scratch in C and released under the Zero Clause BSD license (0BSD): do
what you like with it, no conditions.

It doesn't use OpenGL, Vulkan, X or any library beyond the system's own. The
processor draws everything, and all of the following is this project's own code:

- windows with shadows and animations, which can be moved, resized, snapped to
  halves and quarters of the screen, maximized, minimized and kept above others
- the bar, a menu with search, and menus on the right mouse button that fit what
  was clicked: the background, a title, the bar, a file, a text
- eight backgrounds, drawn to fit any screen, or a PNG or JPEG of your own
- the typeface, made of pen strokes, so it's sharp at every size
- the apps: a terminal that programs treat as an xterm, Files with a trash, a
  text editor, Paint, a picture viewer, a calculator, a system monitor, Mines
  and the settings

It's at an early stage. See "What's missing" below.

## Trying it

    git clone https://github.com/TheBetaFish/BDE.git && cd BDE

On Linux it opens as a window on your own Wayland desktop. You need a C
compiler and make, and nothing else:

    make && ./bryair-desktop

`-s 1600x900` gives it another size.

On bryairBSD it takes over the console that it's started from:

    make && ./bryair-desktop

It has to run as root for now, because only root may read the mouse and the
keyboard, and the computer has to be started with UEFI.

## Making it yours

Right-click the background, or press Super+I. There are light and dark colors,
eight highlight colors, the shape of corners, the speed of animations, the place,
size and look of the bar, what's kept in it, the clock, which side a window's
buttons are on, the mouse and the keyboard, and the terminal's colors. It's all
kept in `~/.config/bryair-desktop/settings`, which is plain text.

## Keys

| Keys | |
| --- | --- |
| Super, Ctrl+Esc | open the menu, then type to search |
| Super+T, Super+E, Super+I | a terminal, the files, the settings |
| Super+Q, Alt+F4 | close the window |
| Super+arrows | left half, right half, maximize, back or minimize |
| Super+M, Super+D | minimize this window, or all |
| Alt+Tab | the next window |
| Super+drag | move a window from anywhere in it |
| Print Screen | save a picture of the screen in Pictures |
| Ctrl+Shift+C, Ctrl+Shift+V | copy and paste in the terminal |
| Ctrl+Shift+plus, Ctrl+minus | bigger and smaller letters in the terminal |
| F2, Delete, Ctrl+X, C, V | rename, trash, cut, copy, paste in Files |
| Ctrl+L, Ctrl+H | type a path, show hidden files |
| Ctrl+S, Z, Y, F | save, undo, redo, find in the text editor |
| Ctrl+Alt+F1 to F10 | the other consoles (on bryairBSD) |

When it runs in a window on Linux, the desktop around it may keep some of
these keys for itself.

## What's missing

- Programs can't open windows of their own yet. The terminal, the files and the
  others are part of the desktop. That needs a protocol, and is the next step.
- running it as a normal user, and a login screen
- keyboard layouts other than US, and typing accents
- touchpads that report fingers, more than one screen, changing the resolution
- sound, network settings, a web browser
- letters outside of ASCII, apart from a few signs, show as a box

## How it's put together

| File | |
| --- | --- |
| `src/desk.c` | windows, input, and putting the picture together |
| `src/shell.c` | the bar, the menus, the calendar |
| `src/gfx.c`, `src/font.c`, `src/png.c`, `src/jpeg.c` | drawing, text, pictures |
| `src/look.c`, `src/ui.c` | icons, pointers, buttons, switches, scrolling |
| `src/wall.c`, `src/settings.c` | the backgrounds, what's chosen |
| `src/terminal.c`, `src/files.c`, `src/editor.c`, `src/paint.c`, `src/calculator.c`, `src/monitor.c`, `src/mines.c`, `src/config.c`, `src/small.c` | the apps |
| `src/console.c` | screen, mouse and keyboard on bryairBSD |
| `src/wayland.c` | a window on another desktop |
| `src/script.c` | no screen: a script does the clicking, for tests |

`make check` runs the tests. All code here has to be 0BSD, and is written from
specifications, manual pages and system headers, not from other programs' code.
