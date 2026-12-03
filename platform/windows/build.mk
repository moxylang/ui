WINDOWS_ARCH = $(firstword $(subst -, ,$(MOXY_WINDOWS_TARGET)))
WINDOWS_TOOL_PREFIX ?= $(WINDOWS_ARCH)-w64-mingw32
WINDOWS_LLVM = $(findstring gnullvm,$(MOXY_WINDOWS_TARGET))
WINDOWS_CC ?= $(WINDOWS_TOOL_PREFIX)-$(if $(WINDOWS_LLVM),clang,gcc)
WINDOWS_AR ?= $(WINDOWS_TOOL_PREFIX)-ar
WINDOWS_RC ?= $(WINDOWS_TOOL_PREFIX)-windres
WINDOWS_RUN ?=
WINDOWS_OUT = build/windows/$(MOXY_WINDOWS_TARGET)
WINDOWS_CFLAGS = -D_WIN32_WINNT=0x0a00 -DUNICODE -D_UNICODE
WINDOWS_THREADS = -Wl,-Bstatic -lwinpthread -Wl,-Bdynamic
WINDOWS_UNWIND = -Wl,-Bstatic -lunwind -Wl,-Bdynamic
WINDOWS_LIBS = $(WINDOWS_THREADS) -luser32 -ldwmapi -lshell32 -limm32 -luserenv -lws2_32 -ldbghelp -ladvapi32 \
  -lntdll -lole32 -loleaut32 -lpropsys -lruntimeobject -lshcore -luuid $(if $(WINDOWS_LLVM),$(WINDOWS_UNWIND))
