# SPDX-License-Identifier: 0BSD
# Works with both BSD make and GNU make.
PREFIX	?= /usr/local
CFLAGS	?= -O2 -g
WARN	= -Wall -Wextra
FLAGS	= -std=c11 -D_GNU_SOURCE -DLOGO='"data/logo.png"' \
	  -DICONS='"data/icons.png"' -DPREFIX='"$(PREFIX)"' $(WARN) $(CFLAGS)
SRCS	= src/main.c src/desk.c src/shell.c src/ui.c src/look.c src/wall.c \
	  src/space.c \
	  src/settings.c src/gfx.c src/font.c src/letters.c src/png.c src/jpeg.c \
	  src/keys.c src/layouts.c \
	  src/terminal.c src/files.c src/editor.c src/paint.c src/small.c \
	  src/config.c src/calculator.c src/monitor.c src/mines.c \
	  src/link.c src/clients.c src/serve.c src/surfaces.c src/keymap.c \
	  src/net.c src/key.c src/sound.c src/status.c \
	  src/accounts.c src/password.c src/hash.c src/place.c src/disks.c src/screens.c src/update.c src/pick.c src/session.c src/gate.c src/install.c \
	  src/programs.c src/gpu.c src/kms.c src/driver.c \
	  src/console.c src/wayland.c src/script.c
HDRS	= src/desk.h src/gfx.h src/letters.h src/keys.h src/accents.h src/look.h src/settings.h \
	  src/shell.h src/wall.h src/space.h src/color.h src/link.h \
	  src/clients.h src/serve.h src/serve-in.h src/keymap.h \
	  src/net.h src/sound.h src/status.h \
	  src/accounts.h src/password.h src/crypto.h src/roots.h src/place.h src/disks.h src/screens.h src/update.h src/pick.h src/session.h src/gate.h src/install.h \
	  src/programs.h src/gpu.h src/kms.h src/driver.h src/vk.h src/shaders.h lib/bde-wire.h

# What apps need: the protocol, drawing and letters
LIBS	= lib/libbde.a
APPS	= apps/bde-clock apps/bde-snake apps/bde-tasks
APPDATA	= apps/clock.app apps/clock.png apps/snake.app apps/snake.png \
	  apps/tasks.app apps/tasks.png
APPFLAGS = -std=c11 -D_GNU_SOURCE -Ilib $(WARN) $(CFLAGS)

# The desktop's typeface for other programs. The program that writes these runs
# on the computer that builds, whichever one this is built for.
HOSTCC	?= cc
FONTS	= fonts/BryairSans-Regular.ttf fonts/BryairSans-Bold.ttf \
	  fonts/BryairMono-Regular.ttf fonts/BryairMono-Bold.ttf

all: bryair-desktop $(LIBS) $(APPS) $(FONTS)

bryair-desktop: $(SRCS) $(HDRS) data/logo.png data/icons.png
	$(CC) $(FLAGS) $(LDFLAGS) -o $@ $(SRCS) -lm -lpthread

lib/libbde.a: lib/bde.c lib/draw.c lib/ui.c lib/bde.h lib/bde-wire.h src/gfx.c \
    src/font.c src/letters.c src/gfx.h src/letters.h
	$(CC) $(APPFLAGS) -c -o lib/bde.o lib/bde.c
	$(CC) $(APPFLAGS) -c -o lib/draw.o lib/draw.c
	$(CC) $(APPFLAGS) -c -o lib/ui.o lib/ui.c
	rm -f $@
	$(AR) rcs $@ lib/bde.o lib/draw.o lib/ui.o

fonts/mkfont: src/mkfont.c src/letters.c src/letters.h src/gfx.h
	mkdir -p fonts
	$(HOSTCC) -std=c11 -D_GNU_SOURCE $(WARN) -O2 -o $@ src/mkfont.c \
	    src/letters.c -lm

fonts/BryairSans-Regular.ttf: fonts/mkfont
	fonts/mkfont sans plain $@

fonts/BryairSans-Bold.ttf: fonts/mkfont
	fonts/mkfont sans bold $@

fonts/BryairMono-Regular.ttf: fonts/mkfont
	fonts/mkfont mono plain $@

fonts/BryairMono-Bold.ttf: fonts/mkfont
	fonts/mkfont mono bold $@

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

tests/keys: tests/keys.c src/keys.c src/layouts.c src/accents.h src/keymap.c src/letters.c
	$(CC) $(FLAGS) $(LDFLAGS) -o $@ tests/keys.c src/keys.c src/layouts.c \
	    src/keymap.c src/letters.c -lm

tests/key: tests/key.c src/key.c
	$(CC) $(FLAGS) $(LDFLAGS) -o $@ tests/key.c src/key.c

# Compares with the system's own, so this one needs its library.
tests/password: tests/password.c src/password.c src/hash.c src/password.h src/crypto.h
	$(CC) $(FLAGS) -Isrc $(LDFLAGS) -o $@ tests/password.c src/password.c \
	    src/hash.c -lcrypt

# They don't need each other: "make -j8 check" is a lot faster.
CHECKS = check-run check-apps check-way check-fonts check-login check-install \
	check-net check-driver check-place check-disks check-screens check-update

check: $(CHECKS) tests/keys
	tests/keys

$(CHECKS): all tests/probe tests/way tests/key apps/hello
	sh tests/$(@:check-%=%).sh

install: all
	install -d $(DESTDIR)$(PREFIX)/bin $(DESTDIR)$(PREFIX)/lib \
	    $(DESTDIR)$(PREFIX)/include $(DESTDIR)$(PREFIX)/share/bde/apps \
	    $(DESTDIR)$(PREFIX)/share/fonts/bryair
	install -m 755 bryair-desktop $(APPS) $(DESTDIR)$(PREFIX)/bin/
	install -m 644 $(LIBS) $(DESTDIR)$(PREFIX)/lib/
	install -m 644 lib/bde.h $(DESTDIR)$(PREFIX)/include/
	install -m 644 $(APPDATA) $(DESTDIR)$(PREFIX)/share/bde/apps/
	install -m 644 $(FONTS) $(DESTDIR)$(PREFIX)/share/fonts/bryair/

clean:
	rm -rf fonts
	rm -f bryair-desktop $(LIBS) lib/bde.o lib/draw.o lib/ui.o $(APPS) apps/hello \
	    tests/probe tests/way tests/key tests/keys tests/password

.PHONY: all check $(CHECKS) install clean
