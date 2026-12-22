CC = clang
CFLAGS = -std=c17 -Wall -Wextra -Werror -O2
PREFIX ?= /usr/local
CLANKER_MESA_LIB ?=
CLANKER_APP_LIBS = $(if $(CLANKER_MESA_LIB),-L$(CLANKER_MESA_LIB) -Xlinker -rpath -Xlinker $(CLANKER_MESA_LIB) \
	-Xlinker --no-as-needed -l:libGLX_mesa.so.0 -l:libEGL_mesa.so.0 -Xlinker --as-needed)
APPIMAGE_BUNDLER = github:NixOS/bundlers/6280d8d15df60a63548a057130ac7fb5b5106c8b\#toAppImage
RAYLIB_CFLAGS = $(shell pkg-config --cflags raylib)
RAYLIB_LIBS = $(shell pkg-config --libs raylib)
# Raylib links GLFW dynamically. The chat chains its input callbacks on the same library.
GLFW_CFLAGS = $(shell pkg-config --cflags glfw3)
GLFW_LIBS = $(shell pkg-config --libs glfw3)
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
FILE_CFLAGS = $(shell pkg-config --cflags stb libwebp gio-2.0)
FILE_LIBS = $(shell pkg-config --libs libwebp gio-2.0)
GIO_CFLAGS = $(shell pkg-config --cflags gio-2.0)
GIO_LIBS = $(shell pkg-config --libs gio-2.0)
VIDEO_CFLAGS = $(shell pkg-config --cflags mpv)
VIDEO_LIBS = $(shell pkg-config --libs mpv)
AGENT_PLATFORM_SRC = modules/agent/platform_process_linux.c modules/agent/platform_file_linux.c modules/agent/platform_socket_linux.c
AGENT_PROTOCOL_SRC = $(addprefix modules/agent/,agent_protocol.c agent_protocol_launch.c agent_protocol_claude.c agent_protocol_pi.c agent_protocol_codex.c agent_protocol_acp.c)
AGENT_SRC = modules/agent/agent_manager.c modules/agent/agent_content.c $(AGENT_PROTOCOL_SRC) modules/agent/agent_mcp.c modules/agent/agent_mcp_http.c modules/agent/agent_workspace.c modules/agent/agent_background.c modules/agent/agent_review.c modules/agent/agent_browser.c modules/agent/agent_todo.c modules/agent/state_writer.c $(AGENT_PLATFORM_SRC)
AGENT_HDR = modules/agent/agent_manager.h modules/agent/agent_content.h modules/agent/agent_protocol.h modules/agent/agent_protocol_internal.h modules/agent/agent_mcp.h modules/agent/agent_mcp_http.h modules/agent/agent_workspace.h modules/agent/agent_background.h modules/agent/agent_review.h modules/agent/agent_review_page.h modules/agent/agent_browser.h modules/agent/agent_todo.h modules/agent/state_writer.h modules/agent/platform.h
AGENT_CONTENT = $(wildcard skills/*/SKILL.md prompts/*.md)
PI_EXTENSION = modules/agent/agent-mcp.ts
AGY_POLICY_LINUX = modules/agent/agy-policy/linux/.agents/hooks.json
AGY_POLICY_WINDOWS_DIR = modules/agent/agy-policy/windows/.agents
AGY_POLICY_WINDOWS = $(addprefix $(AGY_POLICY_WINDOWS_DIR)/,hooks.json deny.json)
LOADER_HDR = src/module.h src/command.h src/ui.h
BROWSER_HOST = build/clanker-browser-host
BROWSER_HOST_SRC = modules/agent/browser_host_linux.c modules/agent/platform_file_linux.c
# One extension source builds a Chromium and a Firefox variant. Each gets its own manifest.
EXTENSION_SRC = modules/agent/review_extension
EXTENSION_FILES = $(filter-out $(EXTENSION_SRC)/manifest.%.json,$(wildcard $(EXTENSION_SRC)/*))
EXTENSION_BROWSERS = chromium firefox
# Release builds set this from the tag. Browsers accept up to four dot-separated numbers.
EXTENSION_VERSION ?= 0.1.0
EXTENSIONS = $(EXTENSION_BROWSERS:%=build/extensions/%/manifest.json)
EXTENSION_ZIPS = $(EXTENSION_BROWSERS:%=build/clanker-review-%.zip)

STATUS_MODULE = modules/status/status.c
CHAT_MODULE = modules/agent/chat.c
CHAT_SRC = $(AGENT_SRC) modules/agent/voice_capture.c modules/agent/voice_transcribe.c modules/agent/connection_probe.c modules/agent/model_catalog.c modules/agent/chat_editor.c modules/agent/chat_input.c modules/agent/chat_settings.c modules/agent/chat_markdown.c modules/agent/chat_tool.c modules/agent/chat_file.c modules/agent/chat_video.c
CHAT_HDR = $(AGENT_HDR) modules/agent/chat.h modules/agent/voice_capture.h modules/agent/voice_recorder.h modules/agent/voice_transcribe.h modules/agent/connections.h modules/agent/model_catalog.h modules/agent/chat_editor.h modules/agent/chat_input.h modules/agent/chat_settings.h modules/agent/chat_markdown.h modules/agent/chat_tool.h modules/agent/chat_file.h modules/agent/chat_video.h
CHAT_WATCH = $(CHAT_SRC) $(CHAT_HDR) $(PI_EXTENSION) $(AGY_POLICY_LINUX) $(LOADER_HDR) vendor/aids.h
CHAT_COMMON_CFLAGS = $(CPPFLAGS) $(CFLAGS) $(RAYLIB_CFLAGS) $(GLFW_CFLAGS) $(JSON_CFLAGS) $(CURL_CFLAGS) $(MARKDOWN_CFLAGS) $(FILE_CFLAGS) $(VIDEO_CFLAGS)
CHAT_COMMON_LIBS = $(RAYLIB_LIBS) $(GLFW_LIBS) $(JSON_LIBS) $(CURL_LIBS) $(MARKDOWN_LIBS) $(FILE_LIBS) $(VIDEO_LIBS) -lm
CHAT_CFLAGS = $(CHAT_COMMON_CFLAGS) $(CRYPTO_CFLAGS) $(HTTP_CFLAGS)
CHAT_FLAGS = $(CHAT_CFLAGS) -fPIC -shared -Wl,-z,defs
CHAT_LIBS = $(CHAT_COMMON_LIBS) $(CRYPTO_LIBS) $(HTTP_LIBS) -pthread

WINDOWS_RC ?= windres
WINDOWS_LLHTTP_DIR ?= build/windows-deps/llhttp
WINDOWS_LLHTTP_OBJ = $(addprefix build/windows/llhttp-,api.o http.o llhttp.o)
WINDOWS_PLATFORM_SRC = modules/agent/platform_process_windows.c modules/agent/platform_file_windows.c modules/agent/platform_socket_windows.c
WINDOWS_CHAT_SRC = $(filter-out $(AGENT_PLATFORM_SRC),$(CHAT_SRC)) $(WINDOWS_PLATFORM_SRC) modules/agent/voice_recorder_windows.c
WINDOWS_BIN = build/windows/bin
WINDOWS_SHARE = build/windows/share/clanker

CHAT_REGISTER = register $(CHAT_MODULE) $(CHAT_WATCH) -- $(CC) $(CHAT_FLAGS) $(LDFLAGS) {source} $(CHAT_SRC) -o {output} $(CHAT_LIBS)

LINUX_TESTS = test_reload test_loader_ui test_chat test_workspace test_mcp test_peer_messages \
              test_connections test_voice test_agent_tree test_project_editor test_background_panel test_todos test_codex test_reviews test_initial_prompts test_skills test_opening_prompt test_drafts test_input_latch test_ui_persist test_folder_close test_composer_refocus test_keypad_enter test_job_panel_cache test_paint_latency test_ui_responsiveness

.PHONY: all extensions extension-zips run chat-register test-linux test-chat-editor clanker-app clanker-appimage install-clanker clanker-windows
all: build/clanker

run: all $(BROWSER_HOST) $(EXTENSIONS)
	printf '%s\n' 'register $(STATUS_MODULE) $(LOADER_HDR)' \
	              '$(CHAT_REGISTER)' | ./build/clanker

chat-register:
	@printf '%s\n' '$(CHAT_REGISTER)'

test-linux: test-chat-editor
	@set -e; for test in $(LINUX_TESTS); do python3 tests/$$test.py; done

test-chat-editor: build/test-chat-editor
	python3 -c 'import subprocess, tempfile; \
	    state = tempfile.TemporaryDirectory(prefix="clanker-editor-"); \
	    subprocess.run(["./build/test-chat-editor", state.name], check=True)'

build/test-chat-editor: tests/fixtures/chat_editor.c $(CHAT_MODULE) $(CHAT_WATCH) Makefile
	mkdir -p build
	$(CC) $(CHAT_CFLAGS) $(LDFLAGS) $< $(filter-out modules/agent/chat_editor.c,$(CHAT_SRC)) -o $@ $(CHAT_LIBS)

build/test-voice.so: tests/fixtures/voice.c $(CHAT_MODULE) $(CHAT_WATCH) Makefile
	mkdir -p build
	$(CC) $(CHAT_FLAGS) $(LDFLAGS) $< $(CHAT_SRC) -o $@ $(CHAT_LIBS)

$(BROWSER_HOST): $(BROWSER_HOST_SRC) modules/agent/agent_browser.h modules/agent/platform.h vendor/aids.h Makefile
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(JSON_CFLAGS) $(GIO_CFLAGS) $(LDFLAGS) $(BROWSER_HOST_SRC) -o $@ $(JSON_LIBS) $(GIO_LIBS)

extensions: $(EXTENSIONS)

extension-zips: $(EXTENSION_ZIPS)

build/extensions/%/manifest.json: $(EXTENSION_SRC)/manifest.%.json $(EXTENSION_FILES) Makefile
	mkdir -p $(@D)
	install -m644 $(EXTENSION_FILES) $(@D)
	sed 's/"version": "[^"]*"/"version": "$(EXTENSION_VERSION)"/' $< > $@

# Archives keep manifest.json at the top level, as both browsers require.
build/clanker-review-%.zip: build/extensions/%/manifest.json
	rm -f $@
	cd $(<D) && python3 -m zipfile -c $(abspath $@) $(notdir $(EXTENSION_FILES)) manifest.json

build/agents.so: $(CHAT_MODULE) $(CHAT_WATCH) Makefile
	mkdir -p build
	$(CC) $(CHAT_FLAGS) $(LDFLAGS) $(CHAT_MODULE) $(CHAT_SRC) -o $@ $(CHAT_LIBS)

clanker-app: build/clanker-app $(BROWSER_HOST) $(EXTENSIONS)

build/clanker-app: projects/clanker/main.c $(LOADER_HDR) modules/agent/chat.h build/agents.so Makefile
	$(CC) $(CPPFLAGS) $(CFLAGS) $(RAYLIB_CFLAGS) $(LDFLAGS) $< -o $@ -Lbuild -l:agents.so $(RAYLIB_LIBS) $(CLANKER_APP_LIBS) -Wl,-rpath,'$$ORIGIN/../lib'

clanker-appimage:
	mkdir -p build
	nix bundle --bundler '$(APPIMAGE_BUNDLER)' '.#clanker-portable' -o build/clanker-appimage-result
	install -m755 build/clanker-appimage-result build/Clanker.AppImage

install-clanker: clanker-app
	install -Dm755 build/clanker-app '$(DESTDIR)$(PREFIX)/bin/clanker'
	install -Dm755 build/agents.so '$(DESTDIR)$(PREFIX)/lib/agents.so'
	install -Dm755 $(BROWSER_HOST) '$(DESTDIR)$(PREFIX)/share/clanker/$(BROWSER_HOST)'
	@set -e; for browser in $(EXTENSION_BROWSERS); do \
	    install -Dm644 -t '$(DESTDIR)$(PREFIX)/share/clanker/build/extensions/'"$$browser" build/extensions/"$$browser"/*; done
	install -Dm644 assets/Iosevka-Term.ttf '$(DESTDIR)$(PREFIX)/share/clanker/assets/Iosevka-Term.ttf'
	install -Dm644 assets/Iosevka-LICENSE.md '$(DESTDIR)$(PREFIX)/share/clanker/assets/Iosevka-LICENSE.md'
	install -Dm644 $(PI_EXTENSION) '$(DESTDIR)$(PREFIX)/share/clanker/$(PI_EXTENSION)'
	install -Dm644 $(AGY_POLICY_LINUX) '$(DESTDIR)$(PREFIX)/share/clanker/$(AGY_POLICY_LINUX)'
	@set -e; for file in $(AGENT_CONTENT); do install -Dm644 "$$file" '$(DESTDIR)$(PREFIX)/share/clanker/'"$$file"; done

clanker-windows: $(WINDOWS_BIN)/clanker.exe
	install -Dm644 assets/Iosevka-Term.ttf $(WINDOWS_SHARE)/assets/Iosevka-Term.ttf
	install -Dm644 assets/Iosevka-LICENSE.md $(WINDOWS_SHARE)/assets/Iosevka-LICENSE.md
	install -Dm644 $(PI_EXTENSION) $(WINDOWS_SHARE)/$(PI_EXTENSION)
	install -Dm644 -t $(WINDOWS_SHARE)/$(AGY_POLICY_WINDOWS_DIR) $(AGY_POLICY_WINDOWS)
	@set -e; for file in $(AGENT_CONTENT); do install -Dm644 "$$file" '$(WINDOWS_SHARE)/'"$$file"; done

$(WINDOWS_LLHTTP_OBJ): build/windows/llhttp-%.o: $(WINDOWS_LLHTTP_DIR)/src/%.c $(WINDOWS_LLHTTP_DIR)/include/llhttp.h
	mkdir -p build/windows
	$(CC) -std=c17 -O2 -I$(WINDOWS_LLHTTP_DIR)/include -c $< -o $@

$(WINDOWS_BIN)/agents.dll: $(CHAT_MODULE) $(WINDOWS_CHAT_SRC) $(CHAT_HDR) $(LOADER_HDR) vendor/aids.h Makefile $(WINDOWS_LLHTTP_OBJ)
	mkdir -p $(WINDOWS_BIN)
	$(CC) $(CHAT_COMMON_CFLAGS) -DCLANKER_BUILD_DLL -I$(WINDOWS_LLHTTP_DIR)/include $(LDFLAGS) -shared \
	    -Wl,--out-implib,build/windows/libagents.dll.a $(CHAT_MODULE) $(WINDOWS_CHAT_SRC) \
	    $(WINDOWS_LLHTTP_OBJ) -o $@ $(CHAT_COMMON_LIBS) -lcrypto -lws2_32 -lbcrypt -lshell32 -lole32 -luuid -ladvapi32 -lwinmm -pthread

build/windows/clanker-res.o: projects/clanker/windows.rc projects/clanker/windows.manifest
	mkdir -p build/windows
	$(WINDOWS_RC) $< $@

$(WINDOWS_BIN)/clanker.exe: projects/clanker/main.c $(LOADER_HDR) modules/agent/chat.h $(WINDOWS_BIN)/agents.dll build/windows/clanker-res.o Makefile
	$(CC) $(CPPFLAGS) $(CFLAGS) $(RAYLIB_CFLAGS) $(LDFLAGS) -mwindows $< build/windows/clanker-res.o -o $@ -Lbuild/windows -lagents $(RAYLIB_LIBS)

build/clanker: src/main.c $(LOADER_HDR) src/command_parse.h vendor/aids.h Makefile
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(RAYLIB_CFLAGS) $(LDFLAGS) $< -o $@ $(RAYLIB_LIBS) -ldl
