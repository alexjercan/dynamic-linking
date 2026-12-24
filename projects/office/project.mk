# Office project targets (consumer of the dynamic-linking host and modules).

.PHONY: run-office office office-appimage install-office office-windows

run-office: all $(BROWSER_HOST) $(EXTENSIONS)
	printf '%s\n' 'register $(STATUS_MODULE) $(LOADER_HDR)' \
	              '$(OFFICE_REGISTER)' | CLANKER_OFFICE_FOLDER='$(OFFICE_FOLDER)' ./build/linker

office: build/office $(BROWSER_HOST) $(EXTENSIONS)

build/office: build/obj/projects/office/main.o build/office.so build/obj/link.flags Makefile projects/office/project.mk
	$(CC) $(LINK_FLAGS) $< -o $@ -Lbuild -l:office.so $(RAYLIB_LIBS) $(CLANKER_APP_LIBS) -Wl,-rpath,'$$ORIGIN/../lib'

office-appimage:
	mkdir -p build
	nix bundle --bundler '$(APPIMAGE_BUNDLER)' '.#office-portable' -o build/office-appimage-result
	install -m755 build/office-appimage-result build/Office.AppImage

install-office: office
	install -Dm755 build/office '$(DESTDIR)$(PREFIX)/bin/office'
	install -Dm755 build/office.so '$(DESTDIR)$(PREFIX)/lib/office.so'
	$(call install_browser_review,office)
	@set -e; for file in assets/Iosevka-Term.ttf assets/Iosevka-LICENSE.md $(OFFICE_ART) $(OFFICE_CONTENT) $(PI_EXTENSION) $(AGY_POLICY_LINUX); do \
	    install -Dm644 "$$file" '$(DESTDIR)$(PREFIX)/share/office/'"$$file"; done

office-windows: $(WINDOWS_BIN)/office.exe
	$(call install_windows_share,office,$(OFFICE_ART) $(OFFICE_CONTENT))

$(WINDOWS_BIN)/office.exe: build/windows/obj/projects/office/main.o $(WINDOWS_BIN)/office.dll build/windows/app-res.o build/windows/obj/link.flags Makefile projects/office/project.mk
	$(CC) $(LINK_FLAGS) -mwindows $(filter %.o,$^) -o $@ -Lbuild/windows -loffice $(RAYLIB_LIBS)
