# Clanker desktop project targets (consumer of the dynamic-linking host and modules).

.PHONY: run-clanker clanker-app clanker-appimage install-clanker clanker-windows

run-clanker: all $(BROWSER_HOST) $(EXTENSIONS)
	printf '%s\n' 'register $(STATUS_MODULE) $(LOADER_HDR)' \
	              '$(CHAT_REGISTER)' | ./build/clanker

clanker-app: build/clanker-app $(BROWSER_HOST) $(EXTENSIONS)

build/clanker-app: projects/clanker/main.c $(LOADER_HDR) modules/agent/chat.h build/agents.so Makefile projects/clanker/project.mk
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
	@set -e; for file in $(AGENT_CONTENT); do install -Dm644 "$$file" $(WINDOWS_SHARE)/"$$file"; done

build/windows/clanker-res.o: projects/clanker/windows.rc projects/clanker/windows.manifest
	mkdir -p build/windows
	$(WINDOWS_RC) $< $@

$(WINDOWS_BIN)/clanker.exe: projects/clanker/main.c $(LOADER_HDR) modules/agent/chat.h $(WINDOWS_BIN)/agents.dll build/windows/clanker-res.o Makefile projects/clanker/project.mk
	$(CC) $(CPPFLAGS) $(CFLAGS) $(RAYLIB_CFLAGS) $(LDFLAGS) -mwindows $< build/windows/clanker-res.o -o $@ -Lbuild/windows -lagents $(RAYLIB_LIBS)
