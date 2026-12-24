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
AGENT_SRC = modules/agent/agent_manager.c modules/agent/agent_content.c $(AGENT_PROTOCOL_SRC) modules/agent/agent_mcp.c modules/agent/agent_mcp_http.c modules/agent/agent_workspace.c modules/agent/agent_background.c modules/agent/agent_fork.c modules/agent/agent_browser.c modules/agent/agent_todo.c modules/agent/state_writer.c $(AGENT_PLATFORM_SRC)
AGENT_HDR = modules/agent/agent_manager.h modules/agent/agent_content.h modules/agent/agent_protocol.h modules/agent/agent_protocol_internal.h modules/agent/agent_mcp.h modules/agent/agent_mcp_http.h modules/agent/agent_workspace.h modules/agent/agent_background.h modules/agent/agent_fork.h modules/agent/agent_browser.h modules/agent/agent_todo.h modules/agent/state_writer.h modules/agent/platform.h
AGENT_CONTENT = $(wildcard assets/skills/*/SKILL.md assets/prompts/*.md)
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
CHAT_SRC = $(AGENT_SRC) modules/agent/voice_capture.c modules/agent/voice_transcribe.c modules/agent/connection_probe.c modules/agent/model_catalog.c modules/agent/agent_options.c modules/agent/chat_transcript.c modules/agent/chat_editor.c modules/agent/chat_input.c modules/agent/chat_settings.c modules/agent/chat_markdown.c modules/agent/chat_tool.c modules/agent/chat_file.c modules/agent/chat_video.c
CHAT_HDR = $(AGENT_HDR) modules/agent/chat.h modules/agent/voice_capture.h modules/agent/voice_recorder.h modules/agent/voice_transcribe.h modules/agent/connections.h modules/agent/model_catalog.h modules/agent/agent_options.h modules/agent/chat_transcript.h modules/agent/chat_editor.h modules/agent/chat_input.h modules/agent/chat_settings.h modules/agent/chat_markdown.h modules/agent/chat_tool.h modules/agent/chat_file.h modules/agent/chat_video.h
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

OFFICE_MODULE = modules/office/office.c
# The office runs the agent manager and the text parts of the chat window.
OFFICE_UI = $(addprefix modules/office/office_,map sim ui tooltip tool ui_bubble ui_chat ui_monitor ui_folder recent theme ui_clock ui_settings ui_voice ui_paper ui_toast ui_window ui_props ui_todos ui_files ui_jobs ui_coffee sfx cues)
OFFICE_CHAT = $(addprefix modules/agent/chat_,tool editor input markdown transcript file settings) $(addprefix modules/agent/,model_catalog agent_options voice_capture voice_transcribe)
OFFICE_SRC = $(addsuffix .c,$(OFFICE_UI)) $(AGENT_SRC) $(addsuffix .c,$(OFFICE_CHAT)) modules/agent/connection_probe.c
OFFICE_ART = $(sort $(wildcard assets/office/*.png assets/office/sfx/*.wav assets/office/themes/*.json))
OFFICE_CONTENT = $(wildcard assets/office/skills/*/SKILL.md assets/office/prompts/*.md)
OFFICE_WATCH = $(OFFICE_SRC) modules/office/office.h $(addsuffix .h,$(OFFICE_UI) $(OFFICE_CHAT)) modules/agent/connections.h modules/agent/voice_recorder.h $(AGENT_HDR) $(PI_EXTENSION) $(AGY_POLICY_LINUX) $(LOADER_HDR) vendor/aids.h $(OFFICE_ART)
OFFICE_CFLAGS = $(CPPFLAGS) $(CFLAGS) $(RAYLIB_CFLAGS) $(GLFW_CFLAGS) $(MARKDOWN_CFLAGS) $(JSON_CFLAGS) $(CURL_CFLAGS) $(FILE_CFLAGS) $(CRYPTO_CFLAGS) $(HTTP_CFLAGS)
OFFICE_FLAGS = $(OFFICE_CFLAGS) -fPIC -shared -Wl,-z,defs
OFFICE_LIBS = $(RAYLIB_LIBS) $(GLFW_LIBS) $(MARKDOWN_LIBS) $(JSON_LIBS) $(CURL_LIBS) $(FILE_LIBS) $(CRYPTO_LIBS) $(HTTP_LIBS) -lm -pthread
# The agents of the office work in this folder.
OFFICE_FOLDER ?= $(CURDIR)
OFFICE_REGISTER = register $(OFFICE_MODULE) $(OFFICE_WATCH) -- $(CC) $(OFFICE_FLAGS) $(LDFLAGS) {source} $(OFFICE_SRC) -o {output} $(OFFICE_LIBS)

LINUX_TESTS = test_reload test_loader_ui test_office_room test_chat test_workspace test_overseer test_overseer_ui test_overseer_mcp test_overseer_status test_overseer_updates test_btw test_mcp test_peer_messages \
              test_connections test_voice test_agent_tree test_project_editor test_background_panel test_todos test_office test_office_sim test_office_ui test_office_toast test_office_monitor test_office_tools test_office_results test_office_theme test_office_settings test_office_sfx test_office_cues test_office_props test_office_coffee test_office_directory test_office_app test_codex test_initial_prompts test_skills test_opening_prompt test_drafts test_input_latch test_ui_persist test_folder_close test_stop_agent test_voice_send test_file_preview test_composer_refocus test_keypad_enter test_job_panel_cache test_paint_latency test_ui_responsiveness test_sidebar_reorder

.PHONY: all extensions extension-zips run chat-register office-register office-assets test-linux test-chat-editor
all: build/linker

run: all
	./build/linker

chat-register:
	@printf '%s\n' '$(CHAT_REGISTER)'

office-register:
	@printf '%s\n' '$(OFFICE_REGISTER)'

office-assets:
	python3 modules/office/gen_assets.py
	python3 modules/office/gen_sfx.py

test-linux: test-chat-editor build/test-office
	python3 tests/run_linux_tests.py $(LINUX_TESTS:%=tests/%.py)

test-chat-editor: build/test-chat-editor
	python3 -c 'import subprocess, tempfile; \
	    state = tempfile.TemporaryDirectory(prefix="clanker-editor-"); \
	    subprocess.run(["./build/test-chat-editor", state.name], check=True)'

build/test-chat-editor: tests/fixtures/chat_editor.c $(CHAT_MODULE) $(CHAT_WATCH) Makefile
	mkdir -p build
	$(CC) $(CHAT_CFLAGS) $(LDFLAGS) $< $(filter-out modules/agent/chat_editor.c,$(CHAT_SRC)) -o $@ $(CHAT_LIBS)

build/test-office: tests/fixtures/office.c tests/fixtures/agent_mailbox.h $(CHAT_WATCH) Makefile
	mkdir -p build
	$(CC) $(CHAT_CFLAGS) $(LDFLAGS) $< $(CHAT_SRC) -o $@ $(CHAT_LIBS)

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

build/office.so: $(OFFICE_MODULE) $(OFFICE_WATCH) Makefile
	mkdir -p build
	$(CC) $(OFFICE_FLAGS) $(LDFLAGS) $(OFFICE_MODULE) $(OFFICE_SRC) -o $@ $(OFFICE_LIBS)

$(WINDOWS_LLHTTP_OBJ): build/windows/llhttp-%.o: $(WINDOWS_LLHTTP_DIR)/src/%.c $(WINDOWS_LLHTTP_DIR)/include/llhttp.h
	mkdir -p build/windows
	$(CC) -std=c17 -O2 -I$(WINDOWS_LLHTTP_DIR)/include -c $< -o $@

$(WINDOWS_BIN)/agents.dll: $(CHAT_MODULE) $(WINDOWS_CHAT_SRC) $(CHAT_HDR) $(LOADER_HDR) vendor/aids.h Makefile $(WINDOWS_LLHTTP_OBJ)
	mkdir -p $(WINDOWS_BIN)
	$(CC) $(CHAT_COMMON_CFLAGS) -DCLANKER_BUILD_DLL -I$(WINDOWS_LLHTTP_DIR)/include $(LDFLAGS) -shared \
	    -Wl,--out-implib,build/windows/libagents.dll.a $(CHAT_MODULE) $(WINDOWS_CHAT_SRC) \
	    $(WINDOWS_LLHTTP_OBJ) -o $@ $(CHAT_COMMON_LIBS) -lcrypto -lws2_32 -lbcrypt -lshell32 -lole32 -luuid -ladvapi32 -lwinmm -pthread

build/linker: src/main.c $(LOADER_HDR) src/command_parse.h vendor/aids.h Makefile
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(RAYLIB_CFLAGS) $(LDFLAGS) $< -o $@ $(RAYLIB_LIBS) -ldl

-include $(wildcard projects/*/project.mk)
