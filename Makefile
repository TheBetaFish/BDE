# SPDX-License-Identifier: 0BSD
# Works with both BSD make and GNU make.
PREFIX	?= /usr/local
CFLAGS	?= -O2 -g
WARN	= -Wall -Wextra
FLAGS	= -std=c11 -D_GNU_SOURCE -DLOGO='"data/logo.png"' \
	  -DICONS='"data/icons.png"' -DPREFIX='"$(PREFIX)"' $(WARN) $(CFLAGS)
SRCS	= src/main.c src/desk.c src/shell.c src/ui.c src/look.c src/wall.c \
	  src/space.c \
	  src/settings.c src/gfx.c src/font.c src/png.c src/jpeg.c src/keys.c \
	  src/terminal.c src/files.c src/editor.c src/paint.c src/small.c \
	  src/config.c src/calculator.c src/monitor.c src/mines.c \
	  src/link.c src/clients.c src/serve.c src/surfaces.c src/keymap.c \
	  src/programs.c src/gpu.c src/console.c src/wayland.c src/script.c
HDRS	= src/desk.h src/gfx.h src/keys.h src/look.h src/settings.h \
	  src/shell.h src/wall.h src/space.h src/color.h src/link.h \
	  src/clients.h src/serve.h src/serve-in.h src/keymap.h \
	  src/programs.h src/gpu.h src/vk.h src/shaders.h lib/bde-wire.h

# What apps need: the protocol, drawing and letters
LIBS	= lib/libbde.a
APPS	= apps/bde-clock apps/bde-snake apps/bde-tasks
APPDATA	= apps/clock.app apps/clock.png apps/snake.app apps/snake.png \
	  apps/tasks.app apps/tasks.png
APPFLAGS = -std=c11 -D_GNU_SOURCE -Ilib $(WARN) $(CFLAGS)

all: bryair-desktop $(LIBS) $(APPS)

bryair-desktop: $(SRCS) $(HDRS) data/logo.png data/icons.png
	$(CC) $(FLAGS) $(LDFLAGS) -o $@ $(SRCS) -lm -lpthread

lib/libbde.a: lib/bde.c lib/draw.c lib/ui.c lib/bde.h lib/bde-wire.h src/gfx.c \
    src/font.c src/gfx.h
	$(CC) $(APPFLAGS) -c -o lib/bde.o lib/bde.c
	$(CC) $(APPFLAGS) -c -o lib/draw.o lib/draw.c
	$(CC) $(APPFLAGS) -c -o lib/ui.o lib/ui.c
	rm -f $@
	$(AR) rcs $@ lib/bde.o lib/draw.o lib/ui.o

apps/bde-clock: apps/clock.c $(LIBS)
	$(CC) $(APPFLAGS) $(LDFLAGS) -o $@ apps/clock.c $(LIBS) -lm

apps/bde-snake: apps/snake.c $(LIBS)
	$(CC) $(APPFLAGS) $(LDFLAGS) -o $@ apps/snake.c $(LIBS) -lm

apps/bde-tasks: apps/tasks.c $(LIBS)
	$(CC) $(APPFLAGS) $(LDFLAGS) -o $@ apps/tasks.c $(LIBS) -lm

apps/hello: apps/hello.c $(LIBS)
	$(CC) $(APPFLAGS) $(LDFLAGS) -o $@ apps/hello.c $(LIBS) -lm

tests/probe: tests/probe.c $(LIBS)
	$(CC) $(APPFLAGS) $(LDFLAGS) -o $@ tests/probe.c $(LIBS) -lm

# It uses no library: nothing but the protocol.
tests/way: tests/way.c
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ tests/way.c

check: all tests/probe tests/way apps/hello
	sh tests/run.sh
	sh tests/apps.sh
	sh tests/way.sh

install: all
	install -d $(DESTDIR)$(PREFIX)/bin $(DESTDIR)$(PREFIX)/lib \
	    $(DESTDIR)$(PREFIX)/include $(DESTDIR)$(PREFIX)/share/bde/apps
	install -m 755 bryair-desktop $(APPS) $(DESTDIR)$(PREFIX)/bin/
	install -m 644 $(LIBS) $(DESTDIR)$(PREFIX)/lib/
	install -m 644 lib/bde.h $(DESTDIR)$(PREFIX)/include/
	install -m 644 $(APPDATA) $(DESTDIR)$(PREFIX)/share/bde/apps/

clean:
	rm -f bryair-desktop $(LIBS) lib/bde.o lib/draw.o lib/ui.o $(APPS) apps/hello \
	    tests/probe tests/way

.PHONY: all check install clean
