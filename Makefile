# SPDX-License-Identifier: 0BSD
# Works with both BSD make and GNU make.
PREFIX	?= /usr/local
CFLAGS	?= -O2 -g
WARN	= -Wall -Wextra
FLAGS	= -std=c11 -D_GNU_SOURCE -DLOGO='"data/logo.png"' $(WARN) $(CFLAGS)
SRCS	= src/main.c src/desk.c src/shell.c src/ui.c src/look.c src/wall.c \
	  src/settings.c src/gfx.c src/font.c src/png.c src/jpeg.c src/keys.c \
	  src/terminal.c src/files.c src/editor.c src/paint.c src/small.c \
	  src/config.c src/calculator.c src/monitor.c src/mines.c \
	  src/console.c src/wayland.c src/script.c
HDRS	= src/desk.h src/gfx.h src/keys.h src/look.h src/settings.h \
	  src/shell.h src/wall.h

all: bryair-desktop

bryair-desktop: $(SRCS) $(HDRS) data/logo.png
	$(CC) $(FLAGS) $(LDFLAGS) -o $@ $(SRCS) -lm -lpthread

check: bryair-desktop
	sh tests/run.sh

install: bryair-desktop
	install -d $(DESTDIR)$(PREFIX)/bin
	install -m 755 bryair-desktop $(DESTDIR)$(PREFIX)/bin/

clean:
	rm -f bryair-desktop

.PHONY: all check install clean
