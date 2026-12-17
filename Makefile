CC = clang
CFLAGS = -std=c17 -Wall -Wextra -Werror -O2
RAYLIB_CFLAGS = $(shell pkg-config --cflags raylib)
RAYLIB_LIBS = $(shell pkg-config --libs raylib)
JSON_CFLAGS = $(shell pkg-config --cflags json-c)
JSON_LIBS = $(shell pkg-config --libs json-c)
CURL_CFLAGS = $(shell pkg-config --cflags libcurl)
CURL_LIBS = $(shell pkg-config --libs libcurl)
CRYPTO_CFLAGS = $(shell pkg-config --cflags libcrypto)
CRYPTO_LIBS = $(shell pkg-config --libs libcrypto)
HTTP_CFLAGS = $(shell pkg-config --cflags libllhttp)
HTTP_LIBS = $(shell pkg-config --libs libllhttp)
MARKDOWN_CFLAGS = $(shell pkg-config --cflags md4c)
MARKDOWN_LIBS = $(shell pkg-config --libs md4c)
AGENT_SRC = modules/agent/agent_manager.c modules/agent/agent_protocol.c modules/agent/agent_mcp.c modules/agent/agent_mcp_http.c modules/agent/agent_workspace.c
AGENT_HDR = modules/agent/agent_manager.h modules/agent/agent_protocol.h modules/agent/agent_mcp.h modules/agent/agent_mcp_http.h modules/agent/agent_workspace.h
PI_EXTENSION = modules/agent/agent-mcp.ts
LOADER_HDR = src/module.h src/command.h src/ui.h

STATUS_MODULE = modules/status/status.c
CHAT_MODULE = modules/agent/chat.c
CHAT_SRC = $(AGENT_SRC) modules/agent/voice_transcribe.c modules/agent/connection_probe.c modules/agent/chat_markdown.c modules/agent/chat_tool.c
CHAT_HDR = $(AGENT_HDR) modules/agent/voice_capture.h modules/agent/voice_transcribe.h modules/agent/connections.h modules/agent/chat_markdown.h modules/agent/chat_tool.h
CHAT_WATCH = $(CHAT_SRC) $(CHAT_HDR) $(PI_EXTENSION) $(LOADER_HDR) vendor/aids.h
CHAT_CFLAGS = $(CPPFLAGS) $(CFLAGS) $(RAYLIB_CFLAGS) $(JSON_CFLAGS) $(CURL_CFLAGS) $(CRYPTO_CFLAGS) $(HTTP_CFLAGS) $(MARKDOWN_CFLAGS)
CHAT_FLAGS = $(CHAT_CFLAGS) -fPIC -shared -Wl,-z,defs
CHAT_LIBS = $(RAYLIB_LIBS) $(JSON_LIBS) $(CURL_LIBS) $(CRYPTO_LIBS) $(HTTP_LIBS) $(MARKDOWN_LIBS) -pthread

.PHONY: all run test-chat-editor
all: build/clanker

run: all
	printf '%s\n' 'register $(STATUS_MODULE) $(LOADER_HDR)' \
	              'register $(CHAT_MODULE) $(CHAT_WATCH) -- $(CC) $(CHAT_FLAGS) $(LDFLAGS) {source} $(CHAT_SRC) -o {output} $(CHAT_LIBS)' | ./build/clanker

test-chat-editor: build/test-chat-editor
	python3 -c 'import subprocess, tempfile; \
	    state = tempfile.TemporaryDirectory(prefix="clanker-editor-"); \
	    subprocess.run(["./build/test-chat-editor", state.name], check=True)'

build/test-chat-editor: tests/fixtures/chat_editor.c $(CHAT_MODULE) $(CHAT_WATCH) Makefile
	mkdir -p build
	$(CC) $(CHAT_CFLAGS) $(LDFLAGS) $< $(CHAT_SRC) -o $@ $(CHAT_LIBS)

build/test-voice.so: tests/fixtures/voice.c $(CHAT_MODULE) $(CHAT_WATCH) Makefile
	mkdir -p build
	$(CC) $(CHAT_FLAGS) $(LDFLAGS) $< $(CHAT_SRC) -o $@ $(CHAT_LIBS)

build/agents.so: $(CHAT_MODULE) $(CHAT_WATCH) Makefile
	mkdir -p build
	$(CC) $(CHAT_FLAGS) $(LDFLAGS) $(CHAT_MODULE) $(CHAT_SRC) -o $@ $(CHAT_LIBS)

build/clanker: src/main.c $(LOADER_HDR) src/command_parse.h vendor/aids.h Makefile
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(RAYLIB_CFLAGS) $(LDFLAGS) $< -o $@ $(RAYLIB_LIBS) -ldl
