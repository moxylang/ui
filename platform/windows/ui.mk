include platform/windows/build.mk

OUT = $(WINDOWS_OUT)
SOURCES = $(wildcard src/*.mxy)
NATIVE = $(patsubst platform/windows/%.c,$(OUT)/obj/%.o,$(wildcard platform/windows/*.c))
TESTS = $(patsubst tests/%.mxy,$(OUT)/tests/%.exe,$(wildcard tests/*.mxy))

.PHONY: all platform test
all: $(OUT)/libmoxyui.a $(MOXY_NATIVE_LIBS)
platform: $(OUT)/libplatform.a $(MOXY_NATIVE_LIBS)

$(OUT)/libmoxyui.a: $(OUT)/moxyui.o $(NATIVE)
	$(RM) $@.tmp
	$(WINDOWS_AR) rcs $@.tmp $^
	mv $@.tmp $@

$(OUT)/libplatform.a: $(NATIVE)
	$(RM) $@.tmp
	$(WINDOWS_AR) rcs $@.tmp $^
	mv $@.tmp $@

$(OUT)/moxyui.c: $(SOURCES)
	@mkdir -p $(@D)
	$(MOXY) emit src/lib.mxy -o $@

$(OUT)/moxyui.o: $(OUT)/moxyui.c
	$(WINDOWS_CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra $(WINDOWS_CFLAGS) -c $< -o $@

$(OUT)/obj/%.o: platform/windows/%.c
	@mkdir -p $(@D)
	$(WINDOWS_CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra $(WINDOWS_CFLAGS) -MMD -MP -c $< -o $@

$(OUT)/tests/%.c: tests/%.mxy $(SOURCES)
	@mkdir -p $(@D)
	$(MOXY) emit -Isrc $< -o $@

$(OUT)/tests/paintfills.c: tests/fixtures/paintscene.mxy
$(OUT)/tests/scenecore.c: $(wildcard platform/gpu/*.*)

$(OUT)/tests/%.exe: $(OUT)/tests/%.c $(OUT)/libplatform.a $(MOXY_NATIVE_LIBS)
	$(WINDOWS_CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra $(WINDOWS_CFLAGS) $^ $(LDFLAGS) $(WINDOWS_LIBS) -o $@

test: $(TESTS)
	@set -e; for test in $(TESTS); do printf '%s\n' "$$test"; $(WINDOWS_RUN) "$$test"; done

-include $(NATIVE:.o=.d)
