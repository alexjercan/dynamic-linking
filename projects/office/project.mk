# Office project targets (consumer of the dynamic-linking host and modules).

.PHONY: run-office office office-appimage install-office

run-office: all
	printf '%s\n' 'register $(STATUS_MODULE) $(LOADER_HDR)' \
	              '$(OFFICE_REGISTER)' | CLANKER_OFFICE_FOLDER='$(OFFICE_FOLDER)' ./build/linker

office: build/office

build/office: projects/office/main.c $(LOADER_HDR) modules/office/office.h modules/office/office_map.h modules/agent/platform.h build/office.so Makefile projects/office/project.mk
	$(CC) $(CPPFLAGS) $(CFLAGS) $(RAYLIB_CFLAGS) $(LDFLAGS) $< -o $@ -Lbuild -l:office.so $(RAYLIB_LIBS) $(CLANKER_APP_LIBS) -Wl,-rpath,'$$ORIGIN/../lib'

office-appimage:
	mkdir -p build
	nix bundle --bundler '$(APPIMAGE_BUNDLER)' '.#office-portable' -o build/office-appimage-result
	install -m755 build/office-appimage-result build/Office.AppImage

install-office: office
	install -Dm755 build/office '$(DESTDIR)$(PREFIX)/bin/office'
	install -Dm755 build/office.so '$(DESTDIR)$(PREFIX)/lib/office.so'
	@set -e; for file in assets/Iosevka-Term.ttf assets/Iosevka-LICENSE.md $(OFFICE_ART) $(OFFICE_CONTENT) $(PI_EXTENSION) $(AGY_POLICY_LINUX); do \
	    install -Dm644 "$$file" '$(DESTDIR)$(PREFIX)/share/office/'"$$file"; done
