CC = clang
CFLAGS = -std=c17 -Wall -Wextra -Werror -O2
RAYLIB_CFLAGS = $(shell pkg-config --cflags raylib)
RAYLIB_LIBS = $(shell pkg-config --libs raylib)
JSON_CFLAGS = $(shell pkg-config --cflags json-c)
JSON_LIBS = $(shell pkg-config --libs json-c)
CURL_CFLAGS = $(shell pkg-config --cflags libcurl)
CURL_LIBS = $(shell pkg-config --libs libcurl)
AGENT_SRC = modules/agent/agent_service.c modules/agent/agent_protocol.c
AGENT_HDR = modules/agent/agent_protocol.h modules/agent/agent_ipc.h
LOADER_HDR = src/module.h src/command.h src/ui.h

STATUS_MODULE = modules/status/status.c
CHAT_MODULE = modules/agent/chat.c
CHAT_HDR = modules/agent/agent_ipc.h modules/agent/voice_capture.h modules/agent/voice_ipc.h modules/agent/connections.h

.PHONY: all run test-chat-editor
all: build/clanker build/agent-service build/voice-transcribe build/agent-connections

run: all
	printf '%s\n' 'register $(STATUS_MODULE) $(LOADER_HDR)' \
	              'register $(CHAT_MODULE) $(CHAT_HDR) $(LOADER_HDR)' | ./build/clanker

test-chat-editor: build/test-chat-editor
	./build/test-chat-editor

build/test-chat-editor: tests/fixtures/chat_editor.c $(CHAT_MODULE) $(CHAT_HDR) $(LOADER_HDR) vendor/aids.h Makefile
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(RAYLIB_CFLAGS) $(LDFLAGS) $< -o $@ $(RAYLIB_LIBS)

build/clanker: src/main.c $(LOADER_HDR) src/command_parse.h vendor/aids.h Makefile
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(RAYLIB_CFLAGS) $(LDFLAGS) $< -o $@ $(RAYLIB_LIBS) -ldl

build/agent-service: $(AGENT_SRC) $(AGENT_HDR) vendor/aids.h Makefile
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(JSON_CFLAGS) $(LDFLAGS) $(AGENT_SRC) -o $@ $(JSON_LIBS)

build/agent-connections: modules/agent/connection_probe.c modules/agent/connections.h vendor/aids.h Makefile
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(JSON_CFLAGS) $(LDFLAGS) $< -o $@ $(JSON_LIBS)

build/voice-transcribe: modules/agent/voice_transcribe.c modules/agent/voice_ipc.h Makefile
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(JSON_CFLAGS) $(CURL_CFLAGS) $(LDFLAGS) $< -o $@ $(JSON_LIBS) $(CURL_LIBS)
