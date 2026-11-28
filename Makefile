CC?=cc
CFLAGS?=-O2 -Wall
PKGS=sdl2 SDL2_ttf

all: magi

magi: magi.c
	$(CC) $(CFLAGS) -o magi magi.c `pkg-config --cflags --libs $(PKGS)` -lm

strip: magi
	strip magi

clean:
	rm -f magi

.PHONY: all strip clean
