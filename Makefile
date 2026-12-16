CC = clang
CFLAGS = -std=c17 -Wall -Wextra -Werror -O2
RAYLIB_CFLAGS = $(shell pkg-config --cflags raylib)
RAYLIB_LIBS = $(shell pkg-config --libs raylib)
OUT = build/module.so

.PHONY: all module
all: build/clanker

build/clanker: main.c module.h vendor/aids.h Makefile
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(RAYLIB_CFLAGS) $(LDFLAGS) main.c -o $@ $(RAYLIB_LIBS) -ldl

module: module.c module.h Makefile
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(RAYLIB_CFLAGS) $(LDFLAGS) -fPIC -shared -Wl,-z,defs module.c -o "$(OUT)" $(RAYLIB_LIBS)
