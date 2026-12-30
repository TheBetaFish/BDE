# The Bryair Display Protocol

This is how a program opens windows on the desktop. In C, use `lib/bde.h`,
which does all of it for you. This file is for those who want to do it
themselves, in another language for instance. It needs a Unix socket, shared
memory, and nothing else. Like the rest, it's under the 0BSD license.

This is version 2. New in it are `PICK` and `PICKED`.

## The idea

- The app draws its window itself, pixel by pixel, in memory that it shares
  with the desktop. The desktop draws the frame, the title and the shadow, and
  puts it all on the screen.
- The desktop makes that memory and lends it to the app.
- An app draws only when it's its turn, so windows never tear, and nobody
  draws more often than the screen can show.
- An app hears only what's meant for its own windows. It can't see other
  windows, what's typed into them, or the screen.

## The connection

`BDE_SOCKET` in the environment has the path of a Unix stream socket. Connect
to it, and say `HELLO`. The desktop answers with `WELCOME` and `LOOK`. You don't
need to wait for them before you go on.

When the connection ends, the app's windows are gone. When the desktop gets
something impossible, it sends `ERROR` with the reason and ends the connection.

## Messages

All numbers are 32 bits, in the order of bytes that the computer uses, unless
it says otherwise. Every message begins with 8 bytes:

| Bytes | |
|---|---|
| 2 | the size of the whole message with these 8 bytes: a multiple of 4, at most 65532 |
| 2 | what it is: a number from the tables below |
| 4 | the window that it's about, or 0 |

The app picks the numbers of its windows. Any will do, except those of windows
that are open; it's best to never use one twice.

*Text* is its length in bytes, then the text in UTF-8, then zeros up to a
multiple of 4. There's no zero at the end that counts.

Skip messages that you don't know, and ignore values at the end of a message
that you didn't expect. Later versions may add both.

### From the app

| | Name | Values | |
|---|---|---|---|
| 1 | `HELLO` | version, *name* | The first message. The version is the one that the app was made for. The name is what the user sees, up to 63 bytes. If it's the name in an `.app` file, windows get that icon. |
| 2 | `PONG` | number | The answer to `PING`, with its number. |
| 3 | `OPEN` | width, height, flags, *title* | A new window. The size is that of the app's part. Flag 1: the user can't change the size. |
| 4 | `CLOSE` | | |
| 5 | `TITLE` | *title* | |
| 6 | `LEAST` | width, height | The user can't make it smaller than this. |
| 7 | `DRAWN` | serial, x, y, width, height | The picture with this serial is finished, and this part of it is new. |
| 8 | `POINTER` | kind | 0 is the arrow, 1 is for text. |
| 9 | `MENU` | count, and for each: number, flags, *label*, *hint* | A menu where the mouse is, with 1 to 24 rows. Flags: 1 can't be chosen, 2 has a check mark, 4 is just a line. The hint is the key that does the same. Only the window in use can do this. |
| 10 | `NOTICE` | *text* | Shows for a moment. |
| 11 | `COPY` | more, *text* | To the clipboard. A long text goes in pieces, with a more of 1 for all but the last. Only the window in use can do this. |
| 12 | `PASTE` | | Asks for the clipboard. The answer is `PASTED`; it's empty for windows that aren't in use. |
| 13 | `PICK` | save, *name*, *endings* | Lets the user pick a file. Save is 0 to open one, 1 for a place to save to. The name is what's suggested, with a path or without. The endings are like `txt md`, or empty for any. The answer is `PICKED`. Only the window in use can do this. |

### From the desktop

| | Name | Values | |
|---|---|---|---|
| 101 | `WELCOME` | version, width, height | The desktop's version, and the size of the screen. |
| 102 | `LOOK` | count, colors | The colors that the user picked, again whenever they change. See below. |
| 103 | `PING` | number | Answer with `PONG`. An app that doesn't is said to have stopped working when the user tries to close it. |
| 104 | `PICTURE` | serial, width, height, stride | Memory to draw in, in place of any that you had for this window. A file descriptor comes along. |
| 105 | `READY` | serial | What you drew is on the screen, and it's your turn again. |
| 106 | `CLOSING` | | The user wants to close the window. Send `CLOSE`, or ask about what isn't saved. |
| 107 | `GONE` | | The window couldn't be opened, as there are too many. |
| 108 | `FOCUS` | has it | 1: this window gets what's typed. 0: it doesn't any more, and no key counts as held. |
| 109 | `KEY` | state, character, plain, modifiers | State 0 is up, 1 is down, 2 is held and repeats. Plain is the character without shift. |
| 110 | `MOUSE` | what, x, y, button, wheel, clicks, modifiers, held | See below. |
| 111 | `CHOSEN` | number | From the menu. Nothing comes if the user didn't choose. |
| 112 | `PASTED` | more, *text* | In pieces if it's long, like `COPY`. |
| 113 | `ERROR` | *text* | What you did wrong. It's the last message. |
| 114 | `PICKED` | *path* | The file, or nothing if the user picked none. When saving, the user has agreed to replace what's there. |

## Drawing

1. After `OPEN`, a `PICTURE` comes. With its message comes a file descriptor
   (`SCM_RIGHTS`). Map *height* times *stride* bytes of it, shared, to read and
   to write, and close the descriptor.
2. Draw. A pixel is 32 bits, `0xXXRRGGBB`; the highest 8 bits don't matter.
   Rows are *stride* bytes apart, the topmost first.
3. Send `DRAWN` with the serial. From here on it isn't your turn: don't touch
   the memory.
4. When `READY` comes with that serial, you may draw again, now or whenever you
   have something new. What you drew before is still there. For an animation,
   draw at each `READY`. None comes while the window is minimized.

When the size changes, another `PICTURE` comes, at any time. Take it, draw all
of it, and forget the old one. A `DRAWN` with an old serial does no harm.

The size may be smaller than you asked for in `OPEN`, if the screen is small.

## Keys

The character is a Unicode number. Enter is 13, Tab 9, Escape 27 and Backspace
127. Other keys have numbers from 0x200001 on: up, down, left, right, home, end,
page up, page down, insert, delete, an unused one, menu, print, and F1 to F12.

Modifiers are added up: 1 shift, 2 control, 4 alt, 8 super. What the desktop
uses itself, like Super+T, doesn't reach apps.

## The mouse

| What | |
|---|---|
| 0 | a button is down: 1 left, 2 middle, 3 right. Clicks is 2 for a double click. |
| 1 | it's up |
| 2 | the mouse has moved |
| 3 | the wheel has turned by *wheel* / 256 steps; up is positive |
| 4 | the mouse has left the window |

x, y and wheel are signed. While a button is down, moves come even from outside
of the window. Held is 1 while the left button is down.

## Colors and shape

In `LOOK`, count is how many follow. There may be more in later versions. All
but the first and the last are `0xAARRGGBB`:

1. 1 if the look is dark, 0 if it's light
2. accent: what's selected
3. paper, behind text
4. the same for every other row of a list
5. ink: text
6. text that matters less
7. lines
8. what the mouse is over
9. fields to type in
10. the steel of a window at the top
11. the steel of a window at the bottom
12. buttons at the top
13. buttons at the bottom
14. the edge of buttons
15. how round a button is at most: the radius of its corners in pixels, which is
    small when the user likes it square. Older desktops leave this one out.

## .app files

So that the menu finds an app, put a file whose name ends in `.app` into
`~/.local/share/bde/apps`, or `share/bde/apps` where the desktop is installed:

    name=Snake
    run=bde-snake
    icon=snake.png
    words=game play worm
    opens=snake

`run` is a program and what it's given, with spaces between; there are no
quotes. Without a `/` it's looked for next to the file first, then where
programs are. `icon` is a PNG or JPEG next to the file, 64 by 64 or so; without
one, the app gets its first letter. `words` are others that the search finds
it by. `opens` are the endings of files that the app can open. When the user opens
one, the app is started with its path after everything in `run`.
