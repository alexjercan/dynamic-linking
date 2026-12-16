CC = clang
CFLAGS = -std=c17 -Wall -Wextra -Werror -O2
RAYLIB_CFLAGS = $(shell pkg-config --cflags raylib)
RAYLIB_LIBS = $(shell pkg-config --libs raylib)

.PHONY: all module
all: build/loader module

build/loader: loader.c module.h
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(RAYLIB_CFLAGS) $(LDFLAGS) loader.c -o $@ $(RAYLIB_LIBS) -ldl

module: module.c module.h
	mkdir -p build
	@set -eu; \
	out=$$(mktemp build/module.XXXXXXXX.so); \
	$(CC) $(CPPFLAGS) $(CFLAGS) $(RAYLIB_CFLAGS) $(LDFLAGS) -fPIC -shared module.c -o "$$out" $(RAYLIB_LIBS); \
	ln -s "$${out#build/}" "$$out.next"; \
	mv -Tf "$$out.next" build/current.so
