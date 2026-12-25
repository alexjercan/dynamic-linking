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
CHAT_COMMON_CFLAGS = $(CPPFLAGS) $(CFLAGS) $(RAYLIB_CFLAGS) $(GLFW_CFLAGS) $(JSON_CFLAGS) $(CURL_CFLAGS) $(MARKDOWN_CFLAGS) $(FILE_CFLAGS) $(VIDEO_CFLAGS)
CHAT_COMMON_LIBS = $(RAYLIB_LIBS) $(GLFW_LIBS) $(JSON_LIBS) $(CURL_LIBS) $(MARKDOWN_LIBS) $(FILE_LIBS) $(VIDEO_LIBS) -lm
CHAT_LIBS = $(CHAT_COMMON_LIBS) $(CRYPTO_LIBS) $(HTTP_LIBS) -pthread

WINDOWS_RC ?= windres
WINDOWS_LLHTTP_DIR ?= build/windows-deps/llhttp
WINDOWS_LLHTTP_OBJ = $(addprefix build/windows/llhttp-,api.o http.o llhttp.o)
WINDOWS_PLATFORM_SRC = modules/agent/platform_process_windows.c modules/agent/platform_file_windows.c modules/agent/platform_socket_windows.c
WINDOWS_CHAT_SRC = $(filter-out $(AGENT_PLATFORM_SRC),$(CHAT_SRC)) $(WINDOWS_PLATFORM_SRC) modules/agent/voice_recorder_windows.c
WINDOWS_BIN = build/windows/bin

OFFICE_MODULE = modules/office/office.c
# The office runs the agent manager and the text parts of the chat window.
OFFICE_UI = $(addprefix modules/office/office_,map light sim ui tooltip tool ui_bubble ui_chat ui_monitor ui_folder recent theme ui_clock ui_settings ui_voice ui_paper ui_toast ui_window ui_props ui_todos ui_files ui_jobs ui_coffee sfx cues)
OFFICE_CHAT = $(addprefix modules/agent/chat_,tool editor input markdown transcript file settings) $(addprefix modules/agent/,model_catalog agent_options voice_capture voice_transcribe)
OFFICE_SRC = $(addsuffix .c,$(OFFICE_UI)) $(AGENT_SRC) $(addsuffix .c,$(OFFICE_CHAT)) modules/agent/connection_probe.c
OFFICE_ART = $(sort $(wildcard assets/office/*.png assets/office/sfx/*.wav assets/office/themes/*.json))
OFFICE_CONTENT = $(wildcard assets/office/skills/*/SKILL.md assets/office/prompts/*.md)
OFFICE_CFLAGS = $(CPPFLAGS) $(CFLAGS) $(RAYLIB_CFLAGS) $(GLFW_CFLAGS) $(MARKDOWN_CFLAGS) $(JSON_CFLAGS) $(CURL_CFLAGS) $(FILE_CFLAGS) $(CRYPTO_CFLAGS) $(HTTP_CFLAGS)
OFFICE_LIBS = $(RAYLIB_LIBS) $(GLFW_LIBS) $(MARKDOWN_LIBS) $(JSON_LIBS) $(CURL_LIBS) $(FILE_LIBS) $(CRYPTO_LIBS) $(HTTP_LIBS) -lm -pthread
WINDOWS_OFFICE_SRC = $(filter-out $(AGENT_PLATFORM_SRC),$(OFFICE_SRC)) $(WINDOWS_PLATFORM_SRC) modules/agent/voice_recorder_windows.c
# The agents of the office work in this folder.
OFFICE_FOLDER ?= $(CURDIR)

RELOAD_BUILDER = projects/reload-module.sh
RELOAD_WATCH = Makefile $(RELOAD_BUILDER) $(wildcard modules/agent/*.h) $(PI_EXTENSION) $(AGY_POLICY_LINUX) $(LOADER_HDR) vendor/aids.h
CHAT_WATCH = $(CHAT_MODULE) $(CHAT_SRC) $(RELOAD_WATCH)
OFFICE_WATCH = $(OFFICE_MODULE) $(OFFICE_SRC) $(RELOAD_WATCH) $(wildcard modules/office/*.h) $(OFFICE_ART)
CHAT_ENTRY ?= $(CHAT_MODULE)
OFFICE_ENTRY ?= $(OFFICE_MODULE)
CHAT_REGISTER = register $(CHAT_ENTRY) $(filter-out $(CHAT_ENTRY),$(CHAT_WATCH)) -- sh $(RELOAD_BUILDER) chat {source} {output}
OFFICE_REGISTER = register $(OFFICE_ENTRY) $(filter-out $(OFFICE_ENTRY),$(OFFICE_WATCH)) -- sh $(RELOAD_BUILDER) office {source} {output}

CHAT_SUPPORT_OBJ = $(patsubst %.c,build/obj/%.o,$(CHAT_SRC))
OFFICE_SUPPORT_OBJ = $(patsubst %.c,build/obj/%.o,$(OFFICE_SRC))
CHAT_OBJ = build/obj/$(CHAT_MODULE:.c=.o) $(CHAT_SUPPORT_OBJ)
OFFICE_OBJ = build/obj/$(OFFICE_MODULE:.c=.o) $(OFFICE_SUPPORT_OBJ)
BROWSER_HOST_OBJ = $(patsubst %.c,build/obj/%.o,$(BROWSER_HOST_SRC))
CHAT_EDITOR_OBJ = build/obj/tests/fixtures/chat_editor.o $(filter-out build/obj/modules/agent/chat_editor.o,$(CHAT_SUPPORT_OBJ))
TEST_OFFICE_OBJ = build/obj/tests/fixtures/office.o $(CHAT_SUPPORT_OBJ)
TEST_VOICE_OBJ = build/obj/tests/fixtures/voice.o $(CHAT_SUPPORT_OBJ)
WINDOWS_CHAT_OBJ = $(patsubst %.c,build/windows/obj/%.o,$(CHAT_MODULE) $(WINDOWS_CHAT_SRC))
WINDOWS_OFFICE_OBJ = $(patsubst %.c,build/windows/obj/%.o,$(OFFICE_MODULE) $(WINDOWS_OFFICE_SRC))
WINDOWS_CFLAGS = $(CHAT_COMMON_CFLAGS) -DCLANKER_BUILD_DLL -I$(WINDOWS_LLHTTP_DIR)/include -pthread
WINDOWS_MAIN_OBJ = $(patsubst %,build/windows/obj/projects/%/main.o,clanker office)
WINDOWS_LIBS = $(RAYLIB_LIBS) $(GLFW_LIBS) $(JSON_LIBS) $(CURL_LIBS) $(MARKDOWN_LIBS) $(FILE_LIBS) \
    -lcrypto -lws2_32 -lbcrypt -lshell32 -lole32 -luuid -ladvapi32 -lwinmm -lm -pthread
LINK_FLAGS = $(CFLAGS) $(LDFLAGS)
DEPFILES = $(sort $(patsubst %.o,%.d,$(CHAT_OBJ) $(OFFICE_OBJ) $(BROWSER_HOST_OBJ) \
    $(CHAT_EDITOR_OBJ) $(TEST_OFFICE_OBJ) $(TEST_VOICE_OBJ) $(WINDOWS_CHAT_OBJ) $(WINDOWS_OFFICE_OBJ) $(WINDOWS_LLHTTP_OBJ) \
    build/obj/src/main.o build/obj/projects/clanker/main.o build/obj/projects/office/main.o \
    $(WINDOWS_MAIN_OBJ) $(patsubst %.c,build/obj/%.o,$(RELOAD_SOURCE))))

LINUX_TESTS = test_reload test_aids test_loader_ui test_office_room test_chat test_workspace test_overseer test_overseer_ui test_overseer_mcp test_overseer_status test_overseer_updates test_btw test_mcp test_peer_messages \
              test_connections test_voice test_agent_tree test_project_editor test_background_panel test_todos test_office test_office_sim test_office_ui test_office_toast test_office_monitor test_office_tools test_office_results test_office_theme test_office_light test_office_settings test_office_away test_office_sfx test_office_cues test_office_props test_office_coffee test_office_directory test_office_scroll test_office_browser test_office_app test_codex test_initial_prompts test_skills test_opening_prompt test_drafts test_unsent_steer test_input_latch test_ui_persist test_folder_close test_stop_agent test_voice_send test_file_preview test_composer_refocus test_keypad_enter test_job_panel_cache test_paint_latency test_ui_responsiveness test_sidebar_reorder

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

build/test-chat-editor: $(CHAT_EDITOR_OBJ) build/obj/link.flags Makefile
	$(CC) $(LINK_FLAGS) $(filter %.o,$^) -o $@ $(CHAT_LIBS)

build/test-office: $(TEST_OFFICE_OBJ) build/obj/link.flags Makefile
	$(CC) $(LINK_FLAGS) $(filter %.o,$^) -o $@ $(CHAT_LIBS)

build/test-voice.so: $(TEST_VOICE_OBJ) build/obj/link.flags Makefile
	$(CC) -shared -Wl,-z,defs $(LINK_FLAGS) $(filter %.o,$^) -o $@ $(CHAT_LIBS)

$(BROWSER_HOST): $(BROWSER_HOST_OBJ) build/obj/link.flags Makefile
	$(CC) $(LINK_FLAGS) $(filter %.o,$^) -o $@ $(JSON_LIBS) $(GIO_LIBS)

# The native host and the extensions of an installed app. The argument is the name of its share folder.
define install_browser_review
	install -Dm755 $(BROWSER_HOST) '$(DESTDIR)$(PREFIX)/share/$(1)/$(BROWSER_HOST)'
	@set -e; for browser in $(EXTENSION_BROWSERS); do \
	    install -Dm644 -t '$(DESTDIR)$(PREFIX)/share/$(1)/build/extensions/'"$$browser" build/extensions/"$$browser"/*; done
endef

# The resources of a Windows app. The arguments are the name of its share folder and its own files.
define install_windows_share
	@set -e; for file in assets/Iosevka-Term.ttf assets/Iosevka-LICENSE.md $(PI_EXTENSION) $(AGY_POLICY_WINDOWS) $(2); do \
	    install -Dm644 "$$file" build/windows/share/$(1)/"$$file"; done
endef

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

build/agents.so: $(CHAT_OBJ) build/obj/link.flags Makefile
	$(CC) -shared -Wl,-z,defs $(LINK_FLAGS) $(filter %.o,$^) -o $@ $(CHAT_LIBS)

build/office.so: $(OFFICE_OBJ) build/obj/link.flags Makefile
	$(CC) -shared -Wl,-z,defs $(LINK_FLAGS) $(filter %.o,$^) -o $@ $(OFFICE_LIBS)

# The loader supplies a fresh path for each generation. Reuse the normal objects,
# including a different entry object when a test registers its fixture.
RELOAD_chat_OBJ = $(CHAT_SUPPORT_OBJ)
RELOAD_office_OBJ = $(OFFICE_SUPPORT_OBJ)
RELOAD_chat_LIBS = $(CHAT_LIBS)
RELOAD_office_LIBS = $(OFFICE_LIBS)
ifneq ($(RELOAD_OUTPUT),)
.PHONY: reload-module
reload-module: $(RELOAD_OUTPUT)

$(RELOAD_OUTPUT): $(patsubst %.c,build/obj/%.o,$(RELOAD_SOURCE)) $(RELOAD_$(RELOAD_MODULE)_OBJ) build/obj/link.flags Makefile
	mkdir -p $(@D)
	$(CC) -shared -Wl,-z,defs $(LINK_FLAGS) $(RELOAD_LDFLAGS) $(filter %.o,$^) -o $@ $(RELOAD_$(RELOAD_MODULE)_LIBS)
endif

# A flag file changes only when the effective command changes. Keep Office and
# the shared agent objects independent of the mpv headers used by chat_video.c.
shell_quote = '$(subst ','"'"',$(1))'
define record_flags
	@mkdir -p $(@D)
	@printf '%s\n' $(call shell_quote,$(1)) | cmp -s - $@ || printf '%s\n' $(call shell_quote,$(1)) > $@
endef

.PHONY: force-flags
force-flags:

build/obj/module.flags: force-flags
	$(call record_flags,$(CC) $(OFFICE_CFLAGS) -fPIC -pthread)

build/obj/video.flags: force-flags
	$(call record_flags,$(VIDEO_CFLAGS))

build/obj/browser.flags: force-flags
	$(call record_flags,$(CC) $(CPPFLAGS) $(CFLAGS) $(JSON_CFLAGS) $(GIO_CFLAGS) -fPIC)

build/obj/app.flags build/windows/obj/app.flags: force-flags
	$(call record_flags,$(CC) $(CPPFLAGS) $(CFLAGS) $(RAYLIB_CFLAGS))

build/obj/link.flags build/windows/obj/link.flags: force-flags
	$(call record_flags,$(LDFLAGS) $(CLANKER_MESA_LIB))

build/windows/obj/module.flags: force-flags
	$(call record_flags,$(CC) $(WINDOWS_CFLAGS))

build/windows/obj/llhttp.flags: force-flags
	$(call record_flags,$(CC) $(WINDOWS_LLHTTP_DIR))

OBJECT_FLAGS = $(OFFICE_CFLAGS) -fPIC -pthread
OBJECT_CONFIG = build/obj/module.flags
$(BROWSER_HOST_OBJ): private OBJECT_FLAGS = $(CPPFLAGS) $(CFLAGS) $(JSON_CFLAGS) $(GIO_CFLAGS) -fPIC
$(BROWSER_HOST_OBJ): private OBJECT_CONFIG = build/obj/browser.flags
build/obj/src/main.o build/obj/projects/clanker/main.o build/obj/projects/office/main.o: private OBJECT_FLAGS = $(CPPFLAGS) $(CFLAGS) $(RAYLIB_CFLAGS)
build/obj/src/main.o build/obj/projects/clanker/main.o build/obj/projects/office/main.o: private OBJECT_CONFIG = build/obj/app.flags

build/obj/modules/agent/chat_video.o: private OBJECT_FLAGS = $(OFFICE_CFLAGS) $(VIDEO_CFLAGS) -fPIC -pthread
build/obj/modules/agent/chat_video.o: build/obj/video.flags

.SECONDEXPANSION:
build/obj/%.o: %.c $$(OBJECT_CONFIG) Makefile
	mkdir -p $(@D)
	@# If a source changes during compilation, the next build must see it as newer.
	started=$$(date +%s.%N); pending=$@.$$$$.tmp; \
	    $(CC) $(OBJECT_FLAGS) -MMD -MP -MF "$$pending.d" -MT $@ -c $< -o "$$pending" && \
	    touch -c -d "@$$started" "$$pending" && \
	    mv -f "$$pending.d" $(@:.o=.d) && mv -f "$$pending" $@

WINDOWS_OBJECT_FLAGS = $(WINDOWS_CFLAGS)
WINDOWS_OBJECT_CONFIG = build/windows/obj/module.flags
$(WINDOWS_MAIN_OBJ): private WINDOWS_OBJECT_FLAGS = $(CPPFLAGS) $(CFLAGS) $(RAYLIB_CFLAGS)
$(WINDOWS_MAIN_OBJ): private WINDOWS_OBJECT_CONFIG = build/windows/obj/app.flags

build/windows/obj/%.o: %.c $$(WINDOWS_OBJECT_CONFIG) Makefile
	mkdir -p $(@D)
	$(CC) $(WINDOWS_OBJECT_FLAGS) -MMD -MP -c $< -o $@

$(WINDOWS_LLHTTP_OBJ): build/windows/llhttp-%.o: $(WINDOWS_LLHTTP_DIR)/src/%.c build/windows/obj/llhttp.flags Makefile
	mkdir -p $(@D)
	$(CC) -std=c17 -O2 -I$(WINDOWS_LLHTTP_DIR)/include -MMD -MP -c $< -o $@

$(WINDOWS_BIN)/agents.dll: $(WINDOWS_CHAT_OBJ)
$(WINDOWS_BIN)/agents.dll: private WINDOWS_LIBS += $(VIDEO_LIBS)
$(WINDOWS_BIN)/office.dll: $(WINDOWS_OFFICE_OBJ)
$(WINDOWS_BIN)/agents.dll $(WINDOWS_BIN)/office.dll: $(WINDOWS_BIN)/%.dll: $(WINDOWS_LLHTTP_OBJ) build/windows/obj/link.flags Makefile
	mkdir -p $(@D)
	$(CC) $(LINK_FLAGS) -shared -Wl,--out-implib,build/windows/lib$*.dll.a $(filter %.o,$^) -o $@ $(WINDOWS_LIBS)

build/windows/app-res.o: projects/windows.rc projects/windows.manifest
	mkdir -p $(@D)
	$(WINDOWS_RC) $< $@

build/linker: build/obj/src/main.o build/obj/link.flags Makefile
	$(CC) $(LINK_FLAGS) $< -o $@ $(RAYLIB_LIBS) -ldl

-include $(wildcard projects/*/project.mk)
-include $(DEPFILES)
