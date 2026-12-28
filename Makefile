# The xemu libretro core, in plain GNU make: no meson, ninja or python.
#
#   make -j$(nproc)          the core for the system make runs on:
#                            parallel_xbox_libretro.dll in an MSYS2 MINGW64 shell,
#                            parallel_xbox_libretro.so on Linux
#   make platform=win CROSS_PREFIX=x86_64-w64-mingw32-
#                            the Windows core, cross-compiled
#   make ARCH=x86_64         on macOS: the core for that CPU (arm64 or
#                            x86_64; the Mac's own by default)
#   make platform=android NDK=<ndk> ANDROID_ABI=arm64-v8a
#                            the Android core (arm64-v8a or x86_64)
#   make DEBUG=1             unoptimized, with debug information
#   make clean
#
# Makefile.common lists the core's sources and their flags; what QEMU's own
# build would generate is in libretro/gen (libretro/gen/README.md).
#
# GLib is the core's own (libretro/glib), and libslirp is built from deps/
# on it everywhere (Makefile.deps). Windows: every other library the core
# links is built from source in deps/ too, and the DLL needs only Windows'
# own DLLs: nothing but the compiler has to be installed (pacman -S
# mingw-w64-x86_64-gcc make). Linux (x86-64, AArch64): libepoxy comes from
# the system, through pkg-config (README.md, Building). macOS (arm64,
# x86_64): from MacPorts, through pkg-config, as upstream xemu's build
# takes it (scripts/download-macos-libs.py, PKG_CONFIG_LIBDIR pointed at it).

.DEFAULT_GOAL := all

CORE_DIR     := .
TARGET_NAME  := parallel_xbox
DEBUG        ?= 0
PKG_CONFIG   ?= pkg-config

ifeq ($(platform),)
   platform := unix
   UNAME_S := $(shell uname -s)
   ifneq ($(findstring MINGW,$(UNAME_S)),)
      platform := win
   else ifneq ($(findstring MSYS,$(UNAME_S)),)
      platform := win
   else ifneq ($(findstring Darwin,$(UNAME_S)),)
      platform := osx
   endif
endif

# The names libretro's build templates and the old core's Makefile use
ifneq ($(filter win64 windows mingw,$(platform)),)
   override platform := win
endif

# The compilers: the NDK's for Android (NDK, the NDK's directory; the ABI's
# target at API level 29, Android 10), CROSS_PREFIX's, or the system's
# (make's default CC, cc, is not there in MSYS2's MINGW64 shell, gcc is)
ifeq ($(platform),android)
   ANDROID_ABI ?= arm64-v8a
   ifeq ($(ANDROID_ABI),arm64-v8a)
      ANDROID_TARGET := aarch64-linux-android29
   else ifeq ($(ANDROID_ABI),x86_64)
      ANDROID_TARGET := x86_64-linux-android29
   else
      $(error ANDROID_ABI=$(ANDROID_ABI): arm64-v8a or x86_64)
   endif
   ifeq ($(NDK),)
      $(error platform=android needs NDK, the Android NDK's directory)
   endif
   NDK_BIN := $(NDK)/toolchains/llvm/prebuilt/$(shell uname -s | tr A-Z a-z)-x86_64/bin
   CC      := $(NDK_BIN)/$(ANDROID_TARGET)-clang
   AR      := $(NDK_BIN)/llvm-ar
else ifneq ($(CROSS_PREFIX),)
   CC  := $(CROSS_PREFIX)gcc
   AR  := $(CROSS_PREFIX)ar
else ifeq ($(platform),win)
   ifeq ($(origin CC),default)
      CC := gcc
   endif
endif

# The host's CPU: TCG generates code for it. On macOS the compiler builds
# for whichever -arch it is given, so it is ARCH, not the compiler's own.
ifeq ($(platform),osx)
   ARCH ?= $(shell uname -m)
   HOST_TRIPLE := $(ARCH)-apple-darwin
else
   HOST_TRIPLE := $(shell $(CC) -dumpmachine)
endif
ifneq ($(findstring x86_64,$(HOST_TRIPLE)),)
   TCG_ARCH          := i386
   HOST_INCLUDE_ARCH := x86_64
   ARCH_CFLAGS       := -mcx16 -msse2
else ifneq ($(findstring aarch64,$(HOST_TRIPLE))$(findstring arm64,$(HOST_TRIPLE)),)
   TCG_ARCH          := aarch64
   HOST_INCLUDE_ARCH := aarch64
   ARCH_CFLAGS       :=
else
   $(error the core runs on x86-64 and AArch64 hosts, not $(HOST_TRIPLE))
endif

ifeq ($(platform),unix)
   HOST_OS     := posix
   TARGET      := $(TARGET_NAME)_libretro.so
   fpic        := -fPIC
   SHARED      := -shared -Wl,--version-script=$(CORE_DIR)/ui/libretro.map \
                  -Wl,--no-undefined -Wl,-Bsymbolic -Wl,--exclude-libs,ALL \
                  -Wl,-z,relro -Wl,-z,now -Wl,--gc-sections
   OS_INCFLAGS := -isystem $(CORE_DIR)/linux-headers
   OS_CFLAGS   :=
   OS_LIBS     := -lpthread -ldl -lm -lutil

   PKGS := epoxy
   DEPS_CFLAGS := $(shell $(PKG_CONFIG) --cflags $(PKGS)) -pthread
   DEPS_LIBS   := $(shell $(PKG_CONFIG) --libs $(PKGS))
   ifeq ($(DEPS_CFLAGS),-pthread)
      $(error pkg-config found none of: $(PKGS))
   endif
else ifeq ($(platform),win)
   HOST_OS     := win32
   TARGET      := $(TARGET_NAME)_libretro.dll
   fpic        :=
   # -static: libgcc and winpthread go into the DLL too
   # --discard-all: with a section per function the DLL's symbol table
   # would carry a local symbol for every one of them (.text$name,
   # .pdata$name, .xdata$name: 30 MB instead of 22)
   SHARED      := -shared -static -Wl,--no-undefined \
                  -Wl,--exclude-all-symbols -Wl,--gc-sections -Wl,--discard-all
   OS_INCFLAGS :=
   OS_CFLAGS   := -DWIN32 -DVK_USE_PLATFORM_WIN32_KHR
   # a section per function overflows COFF's 32767 sections in the larger
   # files: the big object format has room.
   # No section per variable: GCC puts zeroed ones in .data then, and the
   # DLL carried 9 MB of zeros (libretro/tests/check-dll-zeros.py)
   OS_SECTION_FLAGS := -fno-data-sections -Wa,-mbig-obj
   OS_LIBS     := -lws2_32 -liphlpapi -ladvapi32 -luser32 -lgdi32 -lopengl32
   VENDORED_DEPS := 1
else ifeq ($(platform),osx)
   HOST_OS     := darwin
   TARGET      := $(TARGET_NAME)_libretro.dylib
   fpic        := -fPIC
   # the minimum macOS versions upstream xemu targets
   ifeq ($(ARCH),arm64)
      MACOSX_MIN ?= 13.7.4
   else
      MACOSX_MIN ?= 12.7.5
   endif
   OSX_ARCH_FLAGS := -arch $(ARCH) -mmacosx-version-min=$(MACOSX_MIN)
   # only retro_* are the core's interface, as ui/libretro.map on Linux
   SHARED      := -dynamiclib $(OSX_ARCH_FLAGS) \
                  -Wl,-exported_symbol,_retro_* \
                  -Wl,-headerpad_max_install_names -Wl,-dead_strip
   OS_INCFLAGS :=
   # the Vulkan entry points come from the frontend (MoltenVK), its resolver supplies
   # the rest; Metal surfaces are the frontend's
   OS_CFLAGS   := $(OSX_ARCH_FLAGS) -DVK_USE_PLATFORM_METAL_EXT
   OS_ASFLAGS  := $(OSX_ARCH_FLAGS)
   # CoreFoundation: libretro-common's file paths and VFS
   OS_LIBS     := -lm -lresolv -framework CoreFoundation -framework OpenGL

   PKGS := epoxy
   DEPS_CFLAGS := $(shell $(PKG_CONFIG) --cflags $(PKGS)) -pthread
   DEPS_LIBS   := $(shell $(PKG_CONFIG) --libs $(PKGS))
   ifeq ($(DEPS_CFLAGS),-pthread)
      $(error pkg-config found none of: $(PKGS))
   endif
else ifeq ($(platform),android)
   # Vulkan only, through the frontend's context: no GL renderer, and
   # libepoxy (built from deps/, EGL) only for the core's own GL path
   HOST_OS     := posix
   TARGET      := $(TARGET_NAME)_libretro_android.so
   fpic        := -fPIC
   SHARED      := -shared -Wl,--version-script=$(CORE_DIR)/ui/libretro.map \
                  -Wl,--no-undefined -Wl,-Bsymbolic -Wl,--exclude-libs,ALL \
                  -Wl,-z,relro -Wl,-z,now -Wl,--gc-sections
   OS_INCFLAGS := -isystem $(CORE_DIR)/linux-headers
   OS_CFLAGS   := -DVK_USE_PLATFORM_ANDROID_KHR
   OS_LIBS     := -ldl -lm -llog -landroid
   VENDORED_DEPS := 1
else
   $(error platform=$(platform) is not built by this Makefile: unix (Linux), win, osx or android)
endif

# --- Flags ---------------------------------------------------------------

ifeq ($(DEBUG),1)
   OPT := -O0 -g
else
   OPT := -O2
endif

include Makefile.deps
ifeq ($(VENDORED_DEPS),1)
   DEPS_CFLAGS := $(DEPS_VENDORED_CFLAGS)
   DEPS_LIBS   := $(DEP_LIBS)
else
   DEPS_CFLAGS := $(DEPS_VENDORED_CFLAGS) $(DEPS_CFLAGS)
   DEPS_LIBS   := $(DEP_LIBS) $(DEPS_LIBS)
endif

include Makefile.common

# Each function and variable in a section of its own, and the link
# (--gc-sections, -dead_strip on macOS) keeps only what the core's interface
# (retro_*) and QEMU's constructors reach: the QEMU functions nothing in the
# core calls are not in the binary.
SECTION_FLAGS := -ffunction-sections -fdata-sections $(OS_SECTION_FLAGS)
# Every compiled source group, including bundled libraries, must use the
# requested macOS architecture and deployment target.
BASE_FLAGS := $(OPT) $(fpic) $(ARCH_CFLAGS) $(OSX_ARCH_FLAGS) $(SECTION_FLAGS)

# --- Objects -------------------------------------------------------------

obj = $(patsubst %.c,%.o,$(1))

OBJS_UTIL     := $(call obj,$(SOURCES_UTIL) $(SOURCES_HOST))
OBJS_COMMON   := $(call obj,$(SOURCES_COMMON))
OBJS_SYSTEM   := $(call obj,$(SOURCES_SYSTEM))
OBJS_TARGET   := $(call obj,$(SOURCES_TARGET))
OBJS_DSP      := $(call obj,$(SOURCES_DSP))
OBJS_GLOFF    := $(call obj,$(SOURCES_GLOFF))
OBJS_LRCOMMON := $(call obj,$(SOURCES_LRCOMMON))
OBJS_GLIB     := $(call obj,$(SOURCES_GLIB))
OBJS_VK_DISPATCH     := $(call obj,$(SOURCES_VK_DISPATCH))
OBJS_GLSLC    := $(call obj,$(SOURCES_GLSLC))
OBJS_VSH      := $(call obj,$(SOURCES_VSH))
OBJS_DATA     := $(patsubst %.S,%.o,$(SOURCES_DATA_ASM))

# QEMU's utility code is an archive, as meson builds it: its stubs/ stand in
# only for what nothing else defines
LIBQEMUUTIL := $(CORE_DIR)/libqemuutil.a

OBJECTS := $(OBJS_COMMON) $(OBJS_SYSTEM) $(OBJS_TARGET) \
           $(OBJS_DSP) $(OBJS_GLOFF) $(OBJS_LRCOMMON) $(OBJS_GLIB) \
           $(OBJS_VK_DISPATCH) $(OBJS_GLSLC) $(OBJS_VSH) \
           $(OBJS_DATA)

$(OBJS_UTIL):     GROUP_CFLAGS := $(CFLAGS_UTIL)
$(OBJS_COMMON):   GROUP_CFLAGS := $(CFLAGS_COMMON)
$(OBJS_SYSTEM):   GROUP_CFLAGS := $(CFLAGS_SYSTEM)
$(OBJS_TARGET):   GROUP_CFLAGS := $(CFLAGS_TARGET)
$(OBJS_DSP):      GROUP_CFLAGS := $(CFLAGS_DSP)
$(OBJS_GLOFF):    GROUP_CFLAGS := $(CFLAGS_GLOFF)
$(OBJS_LRCOMMON): GROUP_CFLAGS := $(CFLAGS_LRCOMMON)
# Feature flags in Makefile.common also control which common APIs are built.
$(OBJS_LRCOMMON): Makefile.common
$(OBJS_GLIB):     GROUP_CFLAGS := $(CFLAGS_GLIB)
$(OBJS_VK_DISPATCH):     GROUP_CFLAGS := $(CFLAGS_VK_DISPATCH)
$(OBJS_GLSLC):    GROUP_CFLAGS := $(CFLAGS_GLSLC)
# Native vertex/fragment emission borrows state whose headers use QEMU types.
$(CORE_DIR)/hw/xbox/nv2a/pgraph/spv/vsh.o $(CORE_DIR)/hw/xbox/nv2a/pgraph/spv/psh.o: GROUP_CFLAGS := $(CFLAGS_SYSTEM) -I$(CORE_DIR)/deps/spirv-headers/include
$(CORE_DIR)/hw/xbox/nv2a/pgraph/d3d/spv-dxbc.o: GROUP_CFLAGS := $(CFLAGS_SYSTEM) -I$(CORE_DIR)/deps/spirv-headers/include
$(CORE_DIR)/hw/xbox/nv2a/pgraph/d3d/spv-dxil.o: GROUP_CFLAGS := $(CFLAGS_SYSTEM) -I$(CORE_DIR)/deps/spirv-headers/include
$(CORE_DIR)/hw/xbox/nv2a/pgraph/d3d/spv-sm3.o: GROUP_CFLAGS := $(CFLAGS_SYSTEM) -I$(CORE_DIR)/deps/spirv-headers/include
$(CORE_DIR)/hw/xbox/nv2a/pgraph/d3d/spv-air.o: GROUP_CFLAGS := $(CFLAGS_SYSTEM) -I$(CORE_DIR)/deps/spirv-headers/include
# Metal's objects are sent their messages through the Objective-C runtime:
# a Mac's, or that of the tests' stand-in for Metal
ifeq ($(HAVE_METAL),1)
$(filter %/pgraph/metal/back.o,$(OBJS_TARGET)): GROUP_CFLAGS += -I$(CORE_DIR)/deps/spirv-headers/include
$(filter %/ui/libretro.o,$(OBJECTS)): GROUP_CFLAGS += -DHAVE_METAL
ifeq ($(platform),osx)
OS_LIBS += -lobjc
else
$(filter %/pgraph/metal/back.o %/ui/libretro.o,$(OBJECTS)): GROUP_CFLAGS := -I$(CORE_DIR)/libretro/tests/metal/include $(GROUP_CFLAGS)
MTLSIM := $(CORE_DIR)/libretro/tests/metal/libmtlsim.so
OS_LIBS += -L$(dir $(MTLSIM)) -lmtlsim -Wl,-rpath,$(abspath $(dir $(MTLSIM)))
$(TARGET): $(MTLSIM)
$(MTLSIM): $(CORE_DIR)/libretro/tests/metal/mtlsim.c \
		$(CORE_DIR)/libretro/tests/metal/mtlsim.h \
		$(CORE_DIR)/libretro/tests/metal/mtlsim_host.h
	$(CC) -O2 -g -std=gnu99 -Wall -fPIC -shared -ffp-contract=off \
		-I$(CORE_DIR)/libretro/tests/metal/include -o $@ $< -lpthread -lm -ldl
endif
endif
$(OBJS_VSH):      GROUP_CFLAGS := $(CFLAGS_VSH)
# MinGW's __try1/__except1 (util/oslib-win32.c) put the exception handler's
# directives in .text, which the assembler rejects in a function's own
# section: that file keeps one .text
$(CORE_DIR)/util/oslib-win32.o: BASE_FLAGS := $(OPT) $(fpic) $(ARCH_CFLAGS)

# --- Rules ---------------------------------------------------------------

all: $(TARGET)

# The version and commit the core logs at start: made at every build,
# rewritten only when they change (libretro/version.sh)
VERSION_H := $(GEN_DIR)/xemu-version-macro.h
$(VERSION_H): FORCE
	@sh $(CORE_DIR)/libretro/version.sh $(CORE_DIR) $@
$(CORE_DIR)/xemu-version.o: $(VERSION_H)
FORCE:

$(TARGET): $(OBJECTS) $(LIBQEMUUTIL) $(filter %.a,$(DEPS_LIBS))
	$(CC) -o $@ $(SHARED) $(fpic) $(LDFLAGS) $(OBJECTS) $(LIBQEMUUTIL) \
		$(DEPS_LIBS) $(OS_LIBS)

$(LIBQEMUUTIL): $(OBJS_UTIL)
	rm -f $@
	$(AR) rcs $@ $^

%.o: %.c
	$(CC) $(BASE_FLAGS) $(GROUP_CFLAGS) $(CFLAGS) -MMD -MP -c -o $@ $<

# .incbin finds data/ from the core's directory
%.o: %.S
	$(CC) $(fpic) $(OS_ASFLAGS) -Wa,-I$(CORE_DIR) -c -o $@ $<

ALL_OBJECTS := $(OBJECTS) $(OBJS_UTIL) $(DEP_OBJECTS)

clean:
	rm -f $(TARGET) $(LIBQEMUUTIL) $(VERSION_H) $(filter %.a,$(DEPS_LIBS))
	rm -f $(ALL_OBJECTS) $(ALL_OBJECTS:.o=.d) $(DSPDIFF) $(DSPDIFF).exe $(DSPAUDIT) $(DSPDMATEST) $(DSPBOOTSTRAP) $(DSPDMASPANS) $(DSPINVALIDATE) $(DSPCOVERAGE) $(DSPFLUSH) $(DSPINIT) $(DSPYMEMORY) $(DSPNATIVE) $(SEEDSHADERS) $(S3TCTEST) $(S3TCTEST).exe $(FILEIOTEST) $(SPVDXBCTEST)

# The DSP JIT against the interpreter (libretro/tests/dspdiff.c), built
# from the DSP's own sources, nothing else of the core: a plain program,
# for the host or for another (make dspdiff CC=aarch64-linux-gnu-gcc,
# run under qemu-aarch64)
DSPDIFF := $(CORE_DIR)/libretro/tests/dspdiff
DSPDIFF_SRC := $(CORE_DIR)/libretro/tests/dspdiff.c \
	$(CORE_DIR)/hw/xbox/mcpx/apu/dsp/dsp_c.c \
	$(CORE_DIR)/hw/xbox/mcpx/apu/dsp/dsp_dma.c \
	$(CORE_DIR)/hw/xbox/mcpx/apu/dsp/interp/dsp_cpu.c \
	$(CORE_DIR)/hw/xbox/mcpx/apu/dsp/jit/dspjit.c
DSP_TEST_HEADERS := $(wildcard $(CORE_DIR)/hw/xbox/mcpx/apu/dsp/*.h \
	$(CORE_DIR)/hw/xbox/mcpx/apu/dsp/interp/*.h \
	$(CORE_DIR)/hw/xbox/mcpx/apu/dsp/interp/*.inc \
	$(CORE_DIR)/hw/xbox/mcpx/apu/dsp/jit/*.h)
$(DSPDIFF): $(DSPDIFF_SRC) $(DSP_TEST_HEADERS)
	$(CC) -O2 $(QEMU_CFLAGS) $(ARCH_CFLAGS) -I$(CORE_DIR)/hw/xbox/mcpx/apu/dsp \
		-I$(CORE_DIR)/hw/xbox/mcpx/apu/dsp/interp -o $@ $(DSPDIFF_SRC)
dspdiff: $(DSPDIFF)

DSPFLUSH := $(CORE_DIR)/libretro/tests/dspflush$(if $(filter win,$(platform)),.exe,)
$(DSPFLUSH): $(CORE_DIR)/libretro/tests/test-dsp-flush.c $(DSPDIFF_SRC) $(DSP_TEST_HEADERS)
	$(CC) -O2 $(QEMU_CFLAGS) $(ARCH_CFLAGS) -DDSPJIT_TEST -I$(CORE_DIR)/hw/xbox/mcpx/apu/dsp -I$(CORE_DIR)/hw/xbox/mcpx/apu/dsp/interp -o $@ $(filter-out $(CORE_DIR)/libretro/tests/dspdiff.c,$(DSPDIFF_SRC)) $<
dspflush: $(DSPFLUSH)
	$(DSP_PROGRAM_RUNNER) $(DSPFLUSH)
.PHONY: dspflush

DSPINIT := $(CORE_DIR)/libretro/tests/dspinit$(if $(filter win,$(platform)),.exe,)
$(DSPINIT): $(CORE_DIR)/libretro/tests/test-dsp-init.c $(DSPDIFF_SRC) $(DSP_TEST_HEADERS)
	$(CC) -O2 $(QEMU_CFLAGS) $(ARCH_CFLAGS) -DDSPJIT_TEST -I$(CORE_DIR)/hw/xbox/mcpx/apu/dsp -I$(CORE_DIR)/hw/xbox/mcpx/apu/dsp/interp -o $@ $(filter-out $(CORE_DIR)/libretro/tests/dspdiff.c,$(DSPDIFF_SRC)) $<
dspinit: $(DSPINIT)
	$(DSP_PROGRAM_RUNNER) $(DSPINIT)
.PHONY: dspinit

DSPYMEMORY := $(CORE_DIR)/libretro/tests/dspymemory$(if $(filter win,$(platform)),.exe,)
$(DSPYMEMORY): $(CORE_DIR)/libretro/tests/test-dsp-y-memory.c $(DSPDIFF_SRC) $(DSP_TEST_HEADERS)
	$(CC) -O2 $(QEMU_CFLAGS) $(ARCH_CFLAGS) -DDSPJIT_TEST -I$(CORE_DIR)/hw/xbox/mcpx/apu/dsp -I$(CORE_DIR)/hw/xbox/mcpx/apu/dsp/interp -o $@ $(filter-out $(CORE_DIR)/libretro/tests/dspdiff.c,$(DSPDIFF_SRC)) $<

dspymemory: $(DSPYMEMORY)
	$(DSP_PROGRAM_RUNNER) $(DSPYMEMORY)
.PHONY: dspymemory

DSPCOVERAGE := $(CORE_DIR)/libretro/tests/dspcoverage$(if $(filter win,$(platform)),.exe,)
$(DSPCOVERAGE): $(CORE_DIR)/libretro/tests/test-dsp-coverage.c $(DSPDIFF_SRC) $(DSP_TEST_HEADERS)
	$(CC) -O2 $(QEMU_CFLAGS) $(ARCH_CFLAGS) -DDSPJIT_TEST -I$(CORE_DIR)/hw/xbox/mcpx/apu/dsp -I$(CORE_DIR)/hw/xbox/mcpx/apu/dsp/interp -o $@ $(filter-out $(CORE_DIR)/libretro/tests/dspdiff.c,$(DSPDIFF_SRC)) $<
dspcoverage: $(DSPCOVERAGE)
	$(DSP_PROGRAM_RUNNER) $(DSPCOVERAGE)
.PHONY: dspcoverage

DSPINVALIDATE := $(CORE_DIR)/libretro/tests/dspinvalidate$(if $(filter win,$(platform)),.exe,)
$(DSPINVALIDATE): $(CORE_DIR)/libretro/tests/test-dsp-invalidation.c $(DSPDIFF_SRC) $(DSP_TEST_HEADERS)
	$(CC) -O2 $(QEMU_CFLAGS) $(ARCH_CFLAGS) -DDSPJIT_TEST -I$(CORE_DIR)/hw/xbox/mcpx/apu/dsp -I$(CORE_DIR)/hw/xbox/mcpx/apu/dsp/interp -o $@ $(filter-out $(CORE_DIR)/libretro/tests/dspdiff.c,$(DSPDIFF_SRC)) $<
dspinvalidate: $(DSPINVALIDATE)
	$(DSP_PROGRAM_RUNNER) $(DSPINVALIDATE)
.PHONY: dspinvalidate

DSPDMASPANS := $(CORE_DIR)/libretro/tests/dspdmaspans$(if $(filter win,$(platform)),.exe,)
$(DSPDMASPANS): $(CORE_DIR)/libretro/tests/test-dsp-dma-spans.c $(DSPDIFF_SRC) $(DSP_TEST_HEADERS)
	$(CC) -O2 $(QEMU_CFLAGS) $(ARCH_CFLAGS) -I$(CORE_DIR)/hw/xbox/mcpx/apu/dsp -I$(CORE_DIR)/hw/xbox/mcpx/apu/dsp/interp -o $@ $(filter-out $(CORE_DIR)/libretro/tests/dspdiff.c,$(DSPDIFF_SRC)) $<
dspdmaspans: $(DSPDMASPANS)
	$(DSP_PROGRAM_RUNNER) $(DSPDMASPANS)
.PHONY: dspdmaspans

DSPBOOTSTRAP := $(CORE_DIR)/libretro/tests/dspbootstrap$(if $(filter win,$(platform)),.exe,)
$(DSPBOOTSTRAP): $(CORE_DIR)/libretro/tests/test-dsp-bootstrap.c $(DSPDIFF_SRC) $(DSP_TEST_HEADERS)
	$(CC) -O2 $(QEMU_CFLAGS) $(ARCH_CFLAGS) -I$(CORE_DIR)/hw/xbox/mcpx/apu/dsp -I$(CORE_DIR)/hw/xbox/mcpx/apu/dsp/interp -o $@ $(filter-out $(CORE_DIR)/libretro/tests/dspdiff.c,$(DSPDIFF_SRC)) $<
dspbootstrap: $(DSPBOOTSTRAP)
	$(DSP_PROGRAM_RUNNER) $(DSPBOOTSTRAP)
.PHONY: dspbootstrap

DSPDMATEST := $(CORE_DIR)/libretro/tests/dspdma$(if $(filter win,$(platform)),.exe,)
$(DSPDMATEST): $(CORE_DIR)/libretro/tests/test-dsp-dma.c $(CORE_DIR)/hw/xbox/mcpx/apu/dsp/dsp_dma.c $(DSP_TEST_HEADERS)
	$(CC) -O2 $(QEMU_CFLAGS) $(ARCH_CFLAGS) -o $@ $<
dspdma: $(DSPDMATEST)
	$(DSP_PROGRAM_RUNNER) $(DSPDMATEST)
.PHONY: dspdma

# Production-size blocks must not hide execution through the interpreter.
DSPAUDIT := $(CORE_DIR)/libretro/tests/dspaudit$(if $(filter win,$(platform)),.exe,)
$(DSPAUDIT): $(DSPDIFF_SRC) $(DSP_TEST_HEADERS)
	$(CC) -O2 $(QEMU_CFLAGS) $(ARCH_CFLAGS) -DDSPJIT_TEST -I$(CORE_DIR)/hw/xbox/mcpx/apu/dsp \
		-I$(CORE_DIR)/hw/xbox/mcpx/apu/dsp/interp -o $@ $(DSPDIFF_SRC)
dspnativeprograms: $(DSPAUDIT)
	$(DSP_PROGRAM_RUNNER) $(DSPAUDIT) --frames 1 $(CORE_DIR)/libretro/tests/rom/native-audit-fallback.inc
	@status=0; $(DSP_PROGRAM_RUNNER) $(DSPAUDIT) --require-native --frames 1 $(CORE_DIR)/libretro/tests/rom/native-audit-fallback.inc || status=$$?; \
		test "$$status" -eq 1 || { echo "native audit failed to reject fallback"; exit 1; }
	@status=0; $(DSP_PROGRAM_RUNNER) $(DSPAUDIT) --require-native --max-cycles 10000 --frames 1 $(CORE_DIR)/libretro/tests/rom/native-audit-nonhalt.inc || status=$$?; \
		test "$$status" -eq 1 || { echo "native audit accepted an active nonhalting loop"; exit 1; }
	@for mode in wait stop; do \
		for execution in "" "--until-halt" "--baseline-jit" "--until-halt --baseline-jit"; do \
			$(DSP_PROGRAM_RUNNER) $(DSPAUDIT) --require-native $$execution --frames 100 $(CORE_DIR)/libretro/tests/rom/native-audit-$$mode.inc || exit $$?; \
		done; \
	done
	@for rom in $(CORE_DIR)/libretro/tests/rom/gp*.inc; do \
		case "$$rom" in */gpu.inc) continue;; esac; \
		for seed in 1 2; do \
			$(DSP_PROGRAM_RUNNER) $(DSPAUDIT) --require-native --until-halt --frames 100 --seed $$seed --x 0=4 "$$rom" || exit $$?; \
			$(DSP_PROGRAM_RUNNER) $(DSPAUDIT) --require-native --until-halt --baseline-jit --frames 100 --seed $$seed --x 0=4 "$$rom" || exit $$?; \
		done; \
	done
.PHONY: dspnativeprograms

# Production-size blocks and REP must preserve arithmetic flags through MAX.
dspmax: $(DSPDIFF)
	$(DSPDIFF) --frames 100 --x 0=4 --seed 1 $(CORE_DIR)/libretro/tests/rom/gp-max.inc
	$(DSPDIFF) --frames 100 --x 0=4 --seed 2 $(CORE_DIR)/libretro/tests/rom/gp-max.inc

# Lazy arithmetic flags, conditional calls/returns, jumps and nested loops.
dspjumps: $(DSPDIFF)
	$(DSPDIFF) --frames 100 --x 0=4 --seed 1 $(CORE_DIR)/libretro/tests/rom/gp-jumps.inc
	$(DSPDIFF) --frames 100 --x 0=4 --seed 2 $(CORE_DIR)/libretro/tests/rom/gp-jumps.inc

# Conditional moves must consume flags and keep both paths' accumulators live.
dsptcc: $(DSPDIFF)
	$(DSPDIFF) --frames 100 --x 0=4 --seed 1 $(CORE_DIR)/libretro/tests/rom/gp-tcc.inc
	$(DSPDIFF) --frames 100 --x 0=4 --seed 2 $(CORE_DIR)/libretro/tests/rom/gp-tcc.inc

dspstatus: $(DSPDIFF)
	$(DSPDIFF) --frames 100 --x 0=4 --seed 1 $(CORE_DIR)/libretro/tests/rom/gp-status.inc
	$(DSPDIFF) --frames 100 --x 0=4 --seed 2 $(CORE_DIR)/libretro/tests/rom/gp-status.inc

# Native budget refills must match both the interpreter and the old
# chunked JIT, including its host budget remainder, at every hardware halt.
dspbudget: $(DSPDIFF)
	$(DSPDIFF) --until-halt --frames 100 --x 0=4 --seed 1 $(CORE_DIR)/libretro/tests/rom/gp.inc
	$(DSPDIFF) --until-halt --baseline-jit --frames 100 --x 0=4 --seed 1 $(CORE_DIR)/libretro/tests/rom/gp.inc
	$(DSPDIFF) --until-halt --frames 100 --x 0=4 --seed 2 $(CORE_DIR)/libretro/tests/rom/gp.inc
	$(DSPDIFF) --until-halt --baseline-jit --frames 100 --x 0=4 --seed 2 $(CORE_DIR)/libretro/tests/rom/gp.inc
	$(DSPDIFF) --until-halt --frames 100 --x 0=4 --seed 1 $(CORE_DIR)/libretro/tests/rom/gp-max.inc
	$(DSPDIFF) --until-halt --baseline-jit --frames 100 --x 0=4 --seed 1 $(CORE_DIR)/libretro/tests/rom/gp-max.inc
	$(DSPDIFF) --until-halt --frames 100 --x 0=4 --seed 2 $(CORE_DIR)/libretro/tests/rom/gp-max.inc
	$(DSPDIFF) --until-halt --baseline-jit --frames 100 --x 0=4 --seed 2 $(CORE_DIR)/libretro/tests/rom/gp-max.inc
	$(DSPDIFF) --until-halt --frames 100 --x 0=4 --seed 1 $(CORE_DIR)/libretro/tests/rom/gp-jumps.inc
	$(DSPDIFF) --until-halt --baseline-jit --frames 100 --x 0=4 --seed 1 $(CORE_DIR)/libretro/tests/rom/gp-jumps.inc
	$(DSPDIFF) --until-halt --frames 100 --x 0=4 --seed 2 $(CORE_DIR)/libretro/tests/rom/gp-jumps.inc
	$(DSPDIFF) --until-halt --baseline-jit --frames 100 --x 0=4 --seed 2 $(CORE_DIR)/libretro/tests/rom/gp-jumps.inc
	$(DSPDIFF) --until-halt --frames 100 --x 0=4 --seed 1 $(CORE_DIR)/libretro/tests/rom/gp-tcc.inc
	$(DSPDIFF) --until-halt --baseline-jit --frames 100 --x 0=4 --seed 1 $(CORE_DIR)/libretro/tests/rom/gp-tcc.inc
	$(DSPDIFF) --until-halt --frames 100 --x 0=4 --seed 2 $(CORE_DIR)/libretro/tests/rom/gp-tcc.inc
	$(DSPDIFF) --until-halt --baseline-jit --frames 100 --x 0=4 --seed 2 $(CORE_DIR)/libretro/tests/rom/gp-tcc.inc
	$(DSPDIFF) --until-halt --frames 100 --x 0=4 --seed 1 $(CORE_DIR)/libretro/tests/rom/gp-logical.inc
	$(DSPDIFF) --until-halt --baseline-jit --frames 100 --x 0=4 --seed 1 $(CORE_DIR)/libretro/tests/rom/gp-logical.inc
	$(DSPDIFF) --until-halt --frames 100 --x 0=4 --seed 2 $(CORE_DIR)/libretro/tests/rom/gp-logical.inc
	$(DSPDIFF) --until-halt --baseline-jit --frames 100 --x 0=4 --seed 2 $(CORE_DIR)/libretro/tests/rom/gp-logical.inc
	$(DSPDIFF) --until-halt --frames 100 --x 0=4 --seed 1 $(CORE_DIR)/libretro/tests/rom/gp-status.inc
	$(DSPDIFF) --until-halt --baseline-jit --frames 100 --x 0=4 --seed 1 $(CORE_DIR)/libretro/tests/rom/gp-status.inc
	$(DSPDIFF) --until-halt --frames 100 --x 0=4 --seed 2 $(CORE_DIR)/libretro/tests/rom/gp-status.inc
	$(DSPDIFF) --until-halt --baseline-jit --frames 100 --x 0=4 --seed 2 $(CORE_DIR)/libretro/tests/rom/gp-status.inc

dsplogical: $(DSPDIFF)
	$(DSPDIFF) --frames 100 --x 0=4 --seed 1 $(CORE_DIR)/libretro/tests/rom/gp-logical.inc
	$(DSPDIFF) --frames 100 --x 0=4 --seed 2 $(CORE_DIR)/libretro/tests/rom/gp-logical.inc

# One-instruction blocks let the coverage test compare every architectural
# boundary, and count real interpreter calls rather than translation claims.
DSPNATIVE := $(CORE_DIR)/libretro/tests/dspnative$(if $(filter win,$(platform)),.exe,)
DSPNATIVE_SRC := $(filter-out $(CORE_DIR)/libretro/tests/dspdiff.c,$(DSPDIFF_SRC)) \
	$(CORE_DIR)/libretro/tests/test-dsp-native.c
$(DSPNATIVE): $(CORE_DIR)/libretro/tests/test-dsp-remaining.c.inc $(DSPNATIVE_SRC) $(CORE_DIR)/libretro/tests/dspdiff.c $(DSP_TEST_HEADERS)
	$(CC) -O2 $(QEMU_CFLAGS) $(ARCH_CFLAGS) -DDSPJIT_TEST -DDSPJIT_BLOCK_MAX_INSNS=1 \
		-I$(CORE_DIR)/hw/xbox/mcpx/apu/dsp -I$(CORE_DIR)/hw/xbox/mcpx/apu/dsp/interp \
		-o $@ $(DSPNATIVE_SRC)
dspnative: $(DSPNATIVE)
	$(DSPNATIVE)

# Independent GP/EP decode stress; all machine resets precede worker startup.
DSPDECODE := $(CORE_DIR)/libretro/tests/dspdecode$(if $(filter win,$(platform)),.exe,)
$(DSPDECODE): $(DSPDIFF_SRC) $(CORE_DIR)/libretro/tests/test-dsp-decode.c $(DSP_TEST_HEADERS)
	$(CC) -O2 $(QEMU_CFLAGS) $(ARCH_CFLAGS) -pthread \
		-I$(CORE_DIR)/hw/xbox/mcpx/apu/dsp -I$(CORE_DIR)/hw/xbox/mcpx/apu/dsp/interp \
		-o $@ $(filter-out $(CORE_DIR)/libretro/tests/dspdiff.c,$(DSPDIFF_SRC)) $(CORE_DIR)/libretro/tests/test-dsp-decode.c
dspdecode: $(DSPDECODE)
	$(DSPDECODE)
.PHONY: dspdecode

dsprelative: $(DSPNATIVE) $(DSPDIFF)
	$(DSPNATIVE) --relative
	$(DSPDIFF) --until-halt --frames 100 --x 0=4 --seed 1 $(CORE_DIR)/libretro/tests/rom/gp-relative.inc
	$(DSPDIFF) --until-halt --frames 100 --x 0=4 --seed 2 $(CORE_DIR)/libretro/tests/rom/gp-relative.inc
	$(DSPDIFF) --until-halt --baseline-jit --frames 100 --x 0=4 --seed 1 $(CORE_DIR)/libretro/tests/rom/gp-relative.inc
	$(DSPDIFF) --until-halt --baseline-jit --frames 100 --x 0=4 --seed 2 $(CORE_DIR)/libretro/tests/rom/gp-relative.inc

dsploops: $(DSPNATIVE) $(DSPDIFF)
	$(DSPNATIVE) --loops
	$(DSPDIFF) --until-halt --frames 100 --seed 1 $(CORE_DIR)/libretro/tests/rom/gp-loop-setup.inc
	$(DSPDIFF) --until-halt --frames 100 --seed 2 $(CORE_DIR)/libretro/tests/rom/gp-loop-setup.inc
	$(DSPDIFF) --until-halt --baseline-jit --frames 100 --seed 1 $(CORE_DIR)/libretro/tests/rom/gp-loop-setup.inc
	$(DSPDIFF) --until-halt --baseline-jit --frames 100 --seed 2 $(CORE_DIR)/libretro/tests/rom/gp-loop-setup.inc

DSP_REGISTER_LOOP_ROMS := gp-register-loops gp-register-repeat gp-register-accumulator
dspregisterloops: $(DSPNATIVE) $(DSPDIFF)
	$(DSP_PROGRAM_RUNNER) $(DSPNATIVE) --loops
	@for rom in $(DSP_REGISTER_LOOP_ROMS); do \
		$(DSP_PROGRAM_RUNNER) $(DSPDIFF) --until-halt --frames 100 --seed 1 $(CORE_DIR)/libretro/tests/rom/$$rom.inc || exit $$?; \
		$(DSP_PROGRAM_RUNNER) $(DSPDIFF) --until-halt --frames 100 --seed 2 $(CORE_DIR)/libretro/tests/rom/$$rom.inc || exit $$?; \
		$(DSP_PROGRAM_RUNNER) $(DSPDIFF) --until-halt --baseline-jit --frames 100 --seed 1 $(CORE_DIR)/libretro/tests/rom/$$rom.inc || exit $$?; \
		$(DSP_PROGRAM_RUNNER) $(DSPDIFF) --until-halt --baseline-jit --frames 100 --seed 2 $(CORE_DIR)/libretro/tests/rom/$$rom.inc || exit $$?; \
	done

DSP_COMPARE_ROMS := gp-compare-immediate gp-compare-code-write
dspcompare: $(DSPNATIVE) $(DSPDIFF)
	$(DSP_PROGRAM_RUNNER) $(DSPNATIVE) --compare
	@for rom in $(DSP_COMPARE_ROMS); do \
		$(DSP_PROGRAM_RUNNER) $(DSPDIFF) --until-halt --frames 100 --seed 1 $(CORE_DIR)/libretro/tests/rom/$$rom.inc || exit $$?; \
		$(DSP_PROGRAM_RUNNER) $(DSPDIFF) --until-halt --frames 100 --seed 2 $(CORE_DIR)/libretro/tests/rom/$$rom.inc || exit $$?; \
		$(DSP_PROGRAM_RUNNER) $(DSPDIFF) --until-halt --baseline-jit --frames 100 --seed 1 $(CORE_DIR)/libretro/tests/rom/$$rom.inc || exit $$?; \
		$(DSP_PROGRAM_RUNNER) $(DSPDIFF) --until-halt --baseline-jit --frames 100 --seed 2 $(CORE_DIR)/libretro/tests/rom/$$rom.inc || exit $$?; \
	done

DSP_STARTUP_ROMS := gp-startup-vsl-constant-ram gp-startup-constant-bit-ram gp-startup-constant-class-moves gp-startup-constant-single-ram gp-startup-constant-pair-ram gp-startup-paired-short-ram gp-startup-long-load-flags gp-startup-long-move-limiter gp-startup-short-parallel-ram gp-startup-short-bit-ram gp-startup-halted-store-loops gp-startup-parallel-class-ii gp-startup-parallel-dual-move gp-startup-rep-loop-setup gp-startup-rep-branches gp-startup-rep-events gp-startup-rep-cold-control gp-startup-y-pp-calls gp-startup-cold-control gp-startup-rep-status gp-startup-memory-rep gp-startup-native-rti gp-startup-remaining-arithmetic gp-startup-remaining-control gp-startup-immediate-mac gp-startup-qq-program-movep gp-startup-qq-register-movep gp-startup-control-bitbranches gp-startup-register-relative-calls gp-startup-indirect-relative-calls gp-startup-short-relative-calls gp-startup-pp-relative-calls gp-startup-indirect-memory-bitbranches gp-startup-short-memory-bitbranches gp-startup-bitcall-decode gp-startup-indirect-memory-bitcalls gp-startup-short-memory-bitcalls gp-startup-register-bitcalls gp-startup-pp-calls gp-startup-qq-relative-calls gp-startup-qq-calls gp-startup-qq-jumps gp-startup-qq-branches gp-startup-qq-bits gp-startup-register-logical-shifts gp-startup-merge gp-startup-insert gp-startup-extract gp-startup-extractu gp-startup-leading-bits gp-startup-register-shifts gp-startup-indirect-memory-loops gp-startup-short-memory-loops gp-startup-relative-calls gp-startup-dma-zero gp-startup-register-branches gp-startup-pc-relative-loads gp-startup-rounded-multiply gp-startup-y-long-offset gp-startup-logical-shifts gp-startup-immediate-logic gp-startup-signed-right gp-startup-shift-boundaries gp-startup-offset-control gp-startup-control-bits gp-startup-control gp-startup-peripheral gp-startup-register gp-startup-short-control gp-startup-effective-control gp-startup-register-read gp-startup-peripheral-control gp-startup-multiply gp-startup-normalize gp-startup-divide gp-startup-status-byte gp-startup-memory-bits gp-startup-memory-bit-dma gp-startup-movep-dma gp-startup-move-dma gp-startup-movep-dma-selfrep gp-startup-memory-bit-dma-unpopulated
DSP_STARTUP_ARGS ?= --startup
dspstartup: $(DSPNATIVE) $(DSPDIFF)
	$(DSP_PROGRAM_RUNNER) $(DSPNATIVE) $(DSP_STARTUP_ARGS)
	@for rom in $(DSP_STARTUP_ROMS); do \
		$(DSP_PROGRAM_RUNNER) $(DSPDIFF) --until-halt --frames 100 --seed 1 $(CORE_DIR)/libretro/tests/rom/$$rom.inc || exit $$?; \
		$(DSP_PROGRAM_RUNNER) $(DSPDIFF) --until-halt --frames 100 --seed 2 $(CORE_DIR)/libretro/tests/rom/$$rom.inc || exit $$?; \
		$(DSP_PROGRAM_RUNNER) $(DSPDIFF) --until-halt --baseline-jit --frames 100 --seed 1 $(CORE_DIR)/libretro/tests/rom/$$rom.inc || exit $$?; \
		$(DSP_PROGRAM_RUNNER) $(DSPDIFF) --until-halt --baseline-jit --frames 100 --seed 2 $(CORE_DIR)/libretro/tests/rom/$$rom.inc || exit $$?; \
	done

DSP_PROGRAM_RUNNER ?=
DSP_PROGRAM_ROMS := gp-program-write gp-program-selfrep gp-program-extension gp-program-control gp-program-control-selfrep gp-program-peripheral gp-program-peripheral-selfrep
DSP_PROGRAM_ARGS ?= --program
dspprogram: $(DSPNATIVE) $(DSPDIFF)
	$(DSP_PROGRAM_RUNNER) $(DSPNATIVE) $(DSP_PROGRAM_ARGS)
	@for rom in $(DSP_PROGRAM_ROMS); do \
		$(DSP_PROGRAM_RUNNER) $(DSPDIFF) --until-halt --frames 100 --seed 1 $(CORE_DIR)/libretro/tests/rom/$$rom.inc || exit $$?; \
		$(DSP_PROGRAM_RUNNER) $(DSPDIFF) --until-halt --frames 100 --seed 2 $(CORE_DIR)/libretro/tests/rom/$$rom.inc || exit $$?; \
		$(DSP_PROGRAM_RUNNER) $(DSPDIFF) --until-halt --baseline-jit --frames 100 --seed 1 $(CORE_DIR)/libretro/tests/rom/$$rom.inc || exit $$?; \
		$(DSP_PROGRAM_RUNNER) $(DSPDIFF) --until-halt --baseline-jit --frames 100 --seed 2 $(CORE_DIR)/libretro/tests/rom/$$rom.inc || exit $$?; \
	done

# Every seed-dictionary shader through the GLSL to SPIR-V compiler
# (libretro/tests/seedshaders.c), linked with the core's own generators and
# compiler objects: built after the core, for the host
SEEDSHADERS := $(CORE_DIR)/libretro/tests/seedshaders$(if $(filter win,$(platform)),.exe,)
SEEDSHADERS_OBJS := $(call obj,$(addprefix $(CORE_DIR)/hw/xbox/nv2a/pgraph/, \
		glsl/common.c glsl/geom.c glsl/motion.c glsl/psh.c glsl/shaders.c glsl/vsh.c \
		glsl/vsh-ff.c glsl/vsh-prog.c glsl/uniform-cache.c texture.c swizzle.c \
		d3d/spv-sm3.c d3d/spv-air.c)) \
	$(OBJS_GLSLC) $(OBJS_VSH) $(OBJS_GLIB) $(OBJS_LRCOMMON)
$(SEEDSHADERS): $(CORE_DIR)/libretro/tests/seedshaders.c $(SEEDSHADERS_OBJS) \
		$(LIBQEMUUTIL) $(filter %.a,$(DEPS_LIBS))
	$(CC) -O2 $(CFLAGS_TARGET) $(if $(filter win,$(platform)),-static,) -o $@ $< $(filter-out $< $(filter %.a,$(DEPS_LIBS)),$^) \
		$(DEPS_LIBS) $(OS_LIBS)
seedshaders: $(SEEDSHADERS)

S3TCTEST := $(CORE_DIR)/libretro/tests/s3tctest$(if $(filter win,$(platform)),.exe,)
$(S3TCTEST): $(CORE_DIR)/libretro/tests/test-s3tc.c \
		$(CORE_DIR)/hw/xbox/nv2a/pgraph/s3tc.c \
		$(CORE_DIR)/hw/xbox/nv2a/pgraph/s3tc.h
	$(CC) -O2 $(ARCH_CFLAGS) -std=c11 -I$(CORE_DIR) -o $@ \
		$(CORE_DIR)/libretro/tests/test-s3tc.c \
		$(CORE_DIR)/hw/xbox/nv2a/pgraph/s3tc.c -lm
s3tctest: $(S3TCTEST)

# SPIR-V to DXBC against modules the core's generators made
# (libretro/tests/test-spv-dxbc.c): a plain program, nothing else of the core
SPVDXBCTEST := $(CORE_DIR)/libretro/tests/spvdxbctest$(if $(filter win,$(platform)),.exe,)
$(SPVDXBCTEST): $(CORE_DIR)/libretro/tests/test-spv-dxbc.c \
		$(CORE_DIR)/hw/xbox/nv2a/pgraph/d3d/spv-dxbc.c \
		$(CORE_DIR)/hw/xbox/nv2a/pgraph/d3d/spv-dxbc.h
	$(CC) -O2 $(ARCH_CFLAGS) -I$(CORE_DIR) \
		-isystem $(CORE_DIR)/deps/spirv-headers/include -o $@ \
		$(CORE_DIR)/libretro/tests/test-spv-dxbc.c \
		$(CORE_DIR)/hw/xbox/nv2a/pgraph/d3d/spv-dxbc.c
spvdxbctest: $(SPVDXBCTEST)
	$(SPVDXBCTEST) $(CORE_DIR)/libretro/tests/data/spv-dxbc

# SPIR-V to DXIL against the same modules (libretro/tests/test-spv-dxil.c)
SPVDXILTEST := $(CORE_DIR)/libretro/tests/spvdxiltest$(if $(filter win,$(platform)),.exe,)
$(SPVDXILTEST): $(CORE_DIR)/libretro/tests/test-spv-dxil.c \
		$(CORE_DIR)/hw/xbox/nv2a/pgraph/d3d/spv-dxil.c \
		$(CORE_DIR)/hw/xbox/nv2a/pgraph/d3d/spv-dxil.h \
		$(CORE_DIR)/hw/xbox/nv2a/pgraph/d3d/spv-llvm.h \
		$(CORE_DIR)/hw/xbox/nv2a/pgraph/d3d/spv-dxbc.c
	$(CC) -O2 $(ARCH_CFLAGS) -I$(CORE_DIR) \
		-isystem $(CORE_DIR)/deps/spirv-headers/include -o $@ \
		$(CORE_DIR)/libretro/tests/test-spv-dxil.c \
		$(CORE_DIR)/hw/xbox/nv2a/pgraph/d3d/spv-dxil.c \
		$(CORE_DIR)/hw/xbox/nv2a/pgraph/d3d/spv-dxbc.c
spvdxiltest: $(SPVDXILTEST)
	$(SPVDXILTEST) $(CORE_DIR)/libretro/tests/data/spv-dxbc

# SPIR-V to AIR, Metal's, against the same modules (libretro/tests/test-spv-air.c)
SPVAIRTEST := $(CORE_DIR)/libretro/tests/spvairtest$(if $(filter win,$(platform)),.exe,)
SPVAIRTEST_GC := -Wl,--gc-sections
ifeq ($(platform),osx)
SPVAIRTEST_GC := -Wl,-dead_strip
endif
$(SPVAIRTEST): $(CORE_DIR)/libretro/tests/test-spv-air.c \
		$(CORE_DIR)/hw/xbox/nv2a/pgraph/d3d/spv-air.c \
		$(CORE_DIR)/hw/xbox/nv2a/pgraph/d3d/spv-air.h \
		$(CORE_DIR)/hw/xbox/nv2a/pgraph/d3d/spv-llvm.h
	$(CC) -O2 $(ARCH_CFLAGS) $(OSX_ARCH_FLAGS) -ffunction-sections -I$(CORE_DIR) \
		-I$(CORE_DIR)/libretro-common/include \
		-isystem $(CORE_DIR)/deps/spirv-headers/include -o $@ \
		$(CORE_DIR)/libretro/tests/test-spv-air.c \
		$(CORE_DIR)/hw/xbox/nv2a/pgraph/d3d/spv-air.c \
		$(CORE_DIR)/libretro-common/hash/lrc_hash.c \
		$(CORE_DIR)/libretro-common/features/features_cpu.c \
		$(CORE_DIR)/libretro-common/compat/compat_strl.c $(SPVAIRTEST_GC)
spvairtest: $(SPVAIRTEST)
	$(SPVAIRTEST) $(CORE_DIR)/libretro/tests/data/spv-dxbc

# The Metal renderer's back by itself, on the stand-in for Metal
# (libretro/tests/test-metal-back.c): HAVE_METAL=1, on Linux
METALBACKTEST := $(CORE_DIR)/libretro/tests/metalbacktest
METALBACK_SRC := hw/xbox/nv2a/pgraph/d3d/spv-air.c \
	hw/xbox/nv2a/pgraph/s3tc.c hw/xbox/nv2a/pgraph/spv/glslc.c \
	hw/xbox/nv2a/pgraph/spv/glslc_lex.c \
	libretro-common/hash/lrc_hash.c libretro-common/features/features_cpu.c \
	libretro-common/compat/compat_strl.c \
	libretro-common/encodings/encoding_xxh3.c \
	libretro-common/queues/retro_spsc.c \
	libretro-common/rthreads/retro_eventcount.c \
	libretro-common/rthreads/rthreads.c
$(METALBACKTEST): $(CORE_DIR)/libretro/tests/test-metal-back.c \
		$(CORE_DIR)/hw/xbox/nv2a/pgraph/metal/back.o $(MTLSIM) \
		$(addprefix $(CORE_DIR)/,$(METALBACK_SRC))
	$(CC) -O2 -g -std=gnu99 -w -ffunction-sections -DHAVE_THREADS \
		-I$(CORE_DIR)/libretro/tests/metal/include -I$(CORE_DIR) \
		-I$(CORE_DIR)/libretro/tests -I$(CORE_DIR)/libretro-common/include \
		-isystem $(CORE_DIR)/deps/spirv-headers/include -o $@ \
		$(filter %.c %.o,$^) $(MTLSIM) \
		-Wl,-rpath,$(abspath $(dir $(MTLSIM))) -Wl,--gc-sections -lm -lpthread
metalbacktest: $(METALBACKTEST)
	MTLSIM_NATIVE=$(CORE_DIR)/libretro/tests/metal/air_native.py $(METALBACKTEST)
	MTLSIM_GPU=mac MTLSIM_NATIVE=$(CORE_DIR)/libretro/tests/metal/air_native.py $(METALBACKTEST)
	MTLSIM_GPU=phone MTLSIM_NATIVE=$(CORE_DIR)/libretro/tests/metal/air_native.py $(METALBACKTEST)
.PHONY: metalbacktest

# SPIR-V to Direct3D 9 shader model 3 on shaders with known answers
# (libretro/tests/test-spv-sm3.c): the core's compiler, the translator and
# a run of the device's instructions on the CPU
SPVSM3TEST := $(CORE_DIR)/libretro/tests/spvsm3test$(if $(filter win,$(platform)),.exe,)
$(SPVSM3TEST): $(CORE_DIR)/libretro/tests/test-spv-sm3.c \
		$(CORE_DIR)/libretro/tests/sm3-run.h \
		$(CORE_DIR)/hw/xbox/nv2a/pgraph/d3d/spv-sm3.c \
		$(CORE_DIR)/hw/xbox/nv2a/pgraph/d3d/spv-sm3.h \
		$(CORE_DIR)/hw/xbox/nv2a/pgraph/spv/glslc.c \
		$(CORE_DIR)/hw/xbox/nv2a/pgraph/spv/glslc_lex.c
	$(CC) -O2 $(ARCH_CFLAGS) -I$(CORE_DIR) -I$(CORE_DIR)/libretro/tests \
		-isystem $(CORE_DIR)/deps/spirv-headers/include -o $@ \
		$(CORE_DIR)/libretro/tests/test-spv-sm3.c \
		$(CORE_DIR)/hw/xbox/nv2a/pgraph/d3d/spv-sm3.c \
		$(CORE_DIR)/hw/xbox/nv2a/pgraph/spv/glslc.c \
		$(CORE_DIR)/hw/xbox/nv2a/pgraph/spv/glslc_lex.c -lm
spvsm3test: $(SPVSM3TEST)

FILEIOTEST := $(CORE_DIR)/libretro/tests/fileiotest$(if $(filter win,$(platform)),.exe,)
FILEIOTEST_GC := -Wl,--gc-sections
ifeq ($(platform),osx)
FILEIOTEST_GC := -Wl,-dead_strip
endif
$(FILEIOTEST): $(CORE_DIR)/libretro/tests/test-file-io.c \
		$(CORE_DIR)/block/libretro-file.o $(OBJS_LRCOMMON) $(OBJS_GLIB) $(LIBQEMUUTIL)
	$(CC) -O2 $(CFLAGS_TARGET) $(if $(filter win,$(platform)),-static,) -o $@ $^ \
		$(FILEIOTEST_GC) \
		$(DEPS_LIBS) $(OS_LIBS)
fileiotest: $(FILEIOTEST)

# Correctness fixture for mapped compressed QCOW2 input. Build only;
# execute against a disposable generated compressed image through the harness.
QCOWINPUTTEST := $(CORE_DIR)/libretro/tests/qcowinputtest$(if $(filter win,$(platform)),.exe,)
$(QCOWINPUTTEST): $(CORE_DIR)/libretro/tests/test-qcow2-input-view.c \
        $(CORE_DIR)/block/libretro-file.c $(CORE_DIR)/block/libretro-qcow2.c \
        $(CORE_DIR)/block/libretro-file.h $(CORE_DIR)/block/libretro-qcow2.h \
        $(OBJS_LRCOMMON) $(OBJS_GLIB) $(LIBQEMUUTIL)
	$(CC) -O2 $(CFLAGS_TARGET) $(if $(filter win,$(platform)),-static,) -o $@ \
		$(CORE_DIR)/libretro/tests/test-qcow2-input-view.c \
		$(OBJS_LRCOMMON) $(OBJS_GLIB) $(LIBQEMUUTIL) \
		$(FILEIOTEST_GC) $(DEPS_LIBS) $(OS_LIBS)
qcowinputtest: $(QCOWINPUTTEST)
.PHONY: qcowinputtest

.PHONY: all clean dspdiff dspnative dsprelative dsploops dspprogram dspregisterloops dspcompare dspstartup dsptcc dsplogical dspstatus dspbudget seedshaders s3tctest spvsm3test fileiotest FORCE spvdxbctest spvdxiltest spvairtest

-include $(ALL_OBJECTS:.o=.d)

# CPU-only learned native fragment ownership and executable fault controls.
PYTHON ?= python3
vknativefragment:
	$(PYTHON) $(CORE_DIR)/libretro/tests/test-vk-native-fragment-worker.py $(CORE_DIR) $(CC)
.PHONY: vknativefragment

vknativefragmentseed:
	$(PYTHON) $(CORE_DIR)/libretro/tests/test-vk-native-fragment-seed.py $(CORE_DIR) $(CC)
.PHONY: vknativefragmentseed

vknativeadopt:
	$(PYTHON) $(CORE_DIR)/libretro/tests/test-vk-native-ready-adopt.py $(CORE_DIR) $(CC)
.PHONY: vknativeadopt
