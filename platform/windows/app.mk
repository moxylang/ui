include ../ui/platform/windows/build.mk

OUT = $(WINDOWS_OUT)
MOXY_UI_SOURCES = $(wildcard ../ui/src/*.mxy)
PLATFORM = ../ui/$(WINDOWS_OUT)/libplatform.a
ASSETS = $(patsubst assets/%,$(OUT)/assets/%,$(wildcard assets/*.jpg assets/*.gif assets/*.svg) $(FONT_ASSETS))

.PHONY: app run test testwindow testime testdock testaccess testole testfileprompt platform
app: $(OUT)/kitchensink.exe $(ASSETS)
run: app
	$(WINDOWS_RUN) ./$(OUT)/kitchensink.exe

$(OUT)/assets/%: assets/%
	@mkdir -p $(@D)
	install -m 644 $< $@

platform: $(MOXY_NATIVE_LIBS)
	$(MAKE) -C ../ui platform MOXY="$(abspath $(MOXY))" MOXY_WINDOWS_TARGET="$(MOXY_WINDOWS_TARGET)"

$(OUT)/kitchensink.c: $(KITCHEN_SOURCES) $(MOXY_UI_SOURCES)
	@mkdir -p $(@D)
	$(MOXY) emit -I../ui/src src/main.mxy -o $@

$(OUT)/application.o: ../ui/platform/windows/application.rc ../ui/platform/windows/application.manifest
	@mkdir -p $(@D)
	$(WINDOWS_RC) -I ../ui/platform/windows $< $@

$(OUT)/kitchensink.exe: $(OUT)/kitchensink.c $(OUT)/application.o $(MOXY_NATIVE_LIBS) platform
	$(WINDOWS_CC) $(CPPFLAGS) $(CFLAGS) -Isrc -O2 -DNDEBUG -std=c11 -Wall -Wextra $(WINDOWS_CFLAGS) \
		$< $(OUT)/application.o $(PLATFORM) $(MOXY_NATIVE_LIBS) $(LDFLAGS) $(WINDOWS_LIBS) -o $@

$(OUT)/examples.c: tests/examples.mxy $(KITCHEN_SOURCES)
	@mkdir -p $(@D)
	$(MOXY) emit $< -o $@

$(OUT)/examples.exe: $(OUT)/examples.c
	$(WINDOWS_CC) $(CPPFLAGS) $(CFLAGS) -Isrc -std=c11 -Wall -Wextra $< $(LDFLAGS) $(WINDOWS_THREADS) -o $@

test: $(OUT)/examples.exe
	$(WINDOWS_RUN) ./$(OUT)/examples.exe


$(OUT)/window-test.exe: tests/windows.c $(MOXY_NATIVE_LIBS) platform
	$(WINDOWS_CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra $(WINDOWS_CFLAGS) 		$< $(PLATFORM) $(MOXY_NATIVE_LIBS) $(LDFLAGS) $(WINDOWS_LIBS) -o $@

testwindow: $(OUT)/window-test.exe
	$(WINDOWS_RUN) ./$(OUT)/window-test.exe

$(OUT)/ime-test.exe: tests/winime.c $(MOXY_NATIVE_LIBS) platform
	$(WINDOWS_CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra $(WINDOWS_CFLAGS) \
		$< $(PLATFORM) $(MOXY_NATIVE_LIBS) $(LDFLAGS) $(WINDOWS_LIBS) -o $@

testime: $(OUT)/ime-test.exe
	$(WINDOWS_RUN) ./$(OUT)/ime-test.exe

$(OUT)/dock-test.exe: tests/windock.c $(MOXY_NATIVE_LIBS) platform
	$(WINDOWS_CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra $(WINDOWS_CFLAGS) \
		$< $(PLATFORM) $(MOXY_NATIVE_LIBS) $(LDFLAGS) $(WINDOWS_LIBS) -o $@

testdock: $(OUT)/dock-test.exe
	$(WINDOWS_RUN) ./$(OUT)/dock-test.exe

$(OUT)/fileprompt-test.exe: tests/winfileprompt.c $(MOXY_NATIVE_LIBS) platform
	$(WINDOWS_CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra $(WINDOWS_CFLAGS) \
		$< $(PLATFORM) $(MOXY_NATIVE_LIBS) $(LDFLAGS) $(WINDOWS_LIBS) -o $@

testfileprompt: $(OUT)/fileprompt-test.exe
	$(WINDOWS_RUN) ./$(OUT)/fileprompt-test.exe

$(OUT)/access-test.exe: tests/uia.c
	@mkdir -p $(@D)
	$(WINDOWS_CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra $(WINDOWS_CFLAGS) $< \
		$(LDFLAGS) -lole32 -loleaut32 -luser32 -o $@

testaccess: app $(OUT)/access-test.exe
	$(WINDOWS_RUN) ./$(OUT)/access-test.exe

$(OUT)/ole-test.exe: tests/ole.c $(MOXY_NATIVE_LIBS) platform
	$(WINDOWS_CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra $(WINDOWS_CFLAGS) \
		$< $(PLATFORM) $(MOXY_NATIVE_LIBS) $(LDFLAGS) $(WINDOWS_LIBS) -o $@

testole: $(OUT)/ole-test.exe
	$(WINDOWS_RUN) ./$(OUT)/ole-test.exe
