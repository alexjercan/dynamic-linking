# Office project targets (consumer of the dynamic-linking host and modules).

.PHONY: run-office office

run-office: all
	printf '%s\n' 'register $(STATUS_MODULE) $(LOADER_HDR)' \
	              '$(OFFICE_REGISTER)' | CLANKER_OFFICE_FOLDER='$(OFFICE_FOLDER)' ./build/linker

office: build/office

build/office: projects/office/main.c $(OFFICE_MODULE) $(OFFICE_WATCH) Makefile projects/office/project.mk
	mkdir -p build
	$(CC) $(OFFICE_CFLAGS) $(LDFLAGS) $< $(OFFICE_MODULE) $(OFFICE_SRC) -o $@ $(OFFICE_LIBS)
