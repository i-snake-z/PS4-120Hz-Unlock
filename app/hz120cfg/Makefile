# PS4 120Hz Unlock (project dir: hz120cfg) - OpenOrbis homebrew app: per-title
# switches for hz120.prx
#
# Build:  make                       -> eboot.bin (fSELF; goes into the .pkg)
#         make pkg                   -> installable .pkg (needs the assets and
#                                       the sce_module PRXs below)
#
# Requires OO_PS4_TOOLCHAIN to point at an OpenOrbis toolchain checkout.

# Package metadata.
# TITLE_ID must be 4 letters + 5 digits: the console's package installer refused
# "HZ120CFG1" (letters after the digits) with CE-32957-6. Every installed
# homebrew title here follows that shape (PLUG00001, PKGI13337, APOL00004).
TITLE       := PS4 120Hz Unlock
VERSION     := 01.07
TITLE_ID    := HZCF00001
CONTENT_ID  := IV0000-HZCF00001_00-HZ120CFG00000000

# Libraries linked into the ELF.
#   SceNet / SceSsl / SceHttp / SceSysmodule: the two HTTPS features (net.c) -
#   the preset index and the update manifest come off GitHub's raw files, and
#   the sysmodules have to be loaded before sceNetInit/sceSslInit/sceHttpInit.
#   SceAppInstUtil is deliberately NOT linked: on FW 11.00 the linked import of
#   sceAppInstUtilInitialize resolved to nothing and the first call killed the
#   app (PRX_NOT_RESOLVED_FUNCTION) - and the app never installs its own .pkg
#   anyway: it stages it in /data/pkg for Settings -> Package Installer
#   (the three attempts are in docs/remote.md).
#   SceAvSetting is not linked either: the EDID read is done through entries
#   looked up at run time (main.c, av_resolve), because it is the one thing the
#   app can do without - an 11.52 console reported CE-34878-0 the moment the app
#   opened, which is what an import that resolves to nothing looks like.
LIBS        := -lc -lkernel -lSceVideoOut -lScePad -lSceUserService \
               -lSceSystemService \
               -lSceNet -lSceSsl -lSceHttp -lSceSysmodule

# User modules that must sit beside eboot.bin inside the package (the kernel
# refuses to exec without them and the console reports that as "the data is
# corrupted" - see docs/build.md). Defined before the pkg.gp4 rule - a make
# variable is read where the rule is parsed.
LIBMODULES  := sce_module/libc.prx sce_module/libSceFios2.prx

# -I../../common: hzcfg.h (the ini parser) and avs.h (EDID fingerprint) are
# shared with the plugin, so the two can never disagree about the file.
EXTRAFLAGS  := -O2 -I../../common

SRCDIR      := src
INTDIR      := build

# Root vars
TOOLCHAIN   := $(OO_PS4_TOOLCHAIN)
ifeq ($(strip $(TOOLCHAIN)),)
$(error OO_PS4_TOOLCHAIN is not set - see docs/build.md)
endif

CFILES      := $(wildcard $(SRCDIR)/*.c)
OBJS        := $(patsubst $(SRCDIR)/%.c, $(INTDIR)/%.o, $(CFILES))

CFLAGS      := --target=x86_64-pc-freebsd12-elf -fPIC -funwind-tables -c $(EXTRAFLAGS) \
               -isysroot $(TOOLCHAIN) -isystem $(TOOLCHAIN)/include
LDFLAGS     := -m elf_x86_64 -pie --script $(TOOLCHAIN)/link.x --eh-frame-hdr \
               -L$(TOOLCHAIN)/lib $(LIBS) $(TOOLCHAIN)/lib/crt1.o

# Host detection, and the clang/ld path plus the per-OS tool directory: the
# toolchain ships bin/windows, bin/linux and bin/macos builds of every tool.
ifeq ($(OS),Windows_NT)
		SHELL   := $(if $(wildcard C:/PROGRA~1/Git/usr/bin/sh.exe),C:/PROGRA~1/Git/usr/bin/sh.exe,sh.exe)
		EXE     := .exe
		CDIR    := windows
		CC      := clang
		CCX     := clang++
		LD      := ld.lld
else
UNAME_S     := $(shell uname -s)
ifeq ($(UNAME_S),Linux)
		EXE     :=
		CDIR    := linux
		CC      := clang
		CCX     := clang++
		LD      := ld.lld
endif
ifeq ($(UNAME_S),Darwin)
		EXE     :=
		CDIR    := macos
		CC      := /usr/local/opt/llvm/bin/clang
		CCX     := /usr/local/opt/llvm/bin/clang++
		LD      := /usr/local/opt/llvm/bin/ld.lld
endif
endif

ifeq ($(shell command -v $(CC) >/dev/null 2>&1 && echo ok),)
$(error $(CC) not found on PATH - install LLVM 18 and/or add its bin dir to PATH, see docs/build.md)
endif

_unused     := $(shell mkdir -p $(INTDIR))

all: eboot.bin

$(CONTENT_ID).pkg: pkg.gp4
	$(TOOLCHAIN)/bin/$(CDIR)/PkgTool.Core$(EXE) pkg_build $< .

pkg: $(CONTENT_ID).pkg

pkg.gp4: eboot.bin $(LIBMODULES) sce_sys/about/right.sprx sce_sys/param.sfo \
         sce_sys/icon0.png
	$(TOOLCHAIN)/bin/$(CDIR)/create-gp4$(EXE) -out $@ --content-id=$(CONTENT_ID) --files "$^"

# right.sprx is boilerplate; borrow it from the toolchain samples instead of
# committing a binary.
sce_sys/about/right.sprx:
	@mkdir -p sce_sys/about
	cp $(TOOLCHAIN)/samples/system/sce_sys/about/right.sprx $@

# The app's own home-screen icon: assets/icon0.png (512x512 PNG, RGB - the shape
# the PS4 uses for a homebrew tile). Falls back to the toolchain sample when the
# asset is not there, so a bare checkout still builds.
ICON_SRC    := $(wildcard assets/icon0.png)
sce_sys/icon0.png: $(ICON_SRC)
	@mkdir -p sce_sys
	cp $(if $(ICON_SRC),$(ICON_SRC),$(TOOLCHAIN)/samples/system/sce_sys/icon0.png) $@

sce_module/libc.prx:
	@mkdir -p sce_module
	cp $(TOOLCHAIN)/samples/system/sce_module/libc.prx $@

sce_module/libSceFios2.prx:
	@mkdir -p sce_module
	cp $(TOOLCHAIN)/samples/system/sce_module/libSceFios2.prx $@

sce_sys/param.sfo: Makefile
	@mkdir -p sce_sys
	$(TOOLCHAIN)/bin/$(CDIR)/PkgTool.Core$(EXE) sfo_new $@
	$(TOOLCHAIN)/bin/$(CDIR)/PkgTool.Core$(EXE) sfo_setentry $@ APP_TYPE --type Integer --maxsize 4 --value 1
	$(TOOLCHAIN)/bin/$(CDIR)/PkgTool.Core$(EXE) sfo_setentry $@ APP_VER --type Utf8 --maxsize 8 --value '$(VERSION)'
	$(TOOLCHAIN)/bin/$(CDIR)/PkgTool.Core$(EXE) sfo_setentry $@ ATTRIBUTE --type Integer --maxsize 4 --value 0
	$(TOOLCHAIN)/bin/$(CDIR)/PkgTool.Core$(EXE) sfo_setentry $@ CATEGORY --type Utf8 --maxsize 4 --value 'gd'
	$(TOOLCHAIN)/bin/$(CDIR)/PkgTool.Core$(EXE) sfo_setentry $@ CONTENT_ID --type Utf8 --maxsize 48 --value '$(CONTENT_ID)'
	$(TOOLCHAIN)/bin/$(CDIR)/PkgTool.Core$(EXE) sfo_setentry $@ DOWNLOAD_DATA_SIZE --type Integer --maxsize 4 --value 0
	$(TOOLCHAIN)/bin/$(CDIR)/PkgTool.Core$(EXE) sfo_setentry $@ SYSTEM_VER --type Integer --maxsize 4 --value 0
	$(TOOLCHAIN)/bin/$(CDIR)/PkgTool.Core$(EXE) sfo_setentry $@ TITLE --type Utf8 --maxsize 128 --value '$(TITLE)'
	$(TOOLCHAIN)/bin/$(CDIR)/PkgTool.Core$(EXE) sfo_setentry $@ TITLE_ID --type Utf8 --maxsize 12 --value '$(TITLE_ID)'
	$(TOOLCHAIN)/bin/$(CDIR)/PkgTool.Core$(EXE) sfo_setentry $@ VERSION --type Utf8 --maxsize 8 --value '$(VERSION)'

eboot.bin: $(INTDIR) $(OBJS)
	$(LD) $(OBJS) -o $(INTDIR)/hz120cfg.elf $(LDFLAGS)
	$(TOOLCHAIN)/bin/$(CDIR)/create-fself$(EXE) -in=$(INTDIR)/hz120cfg.elf \
		-out=$(INTDIR)/hz120cfg.oelf --eboot "eboot.bin" --paid 0x3800000000000011

$(INTDIR)/%.o: $(SRCDIR)/%.c
	$(CC) $(CFLAGS) -o $@ $<

$(INTDIR):
	@mkdir -p $(INTDIR)

clean:
	rm -rf $(INTDIR) eboot.bin pkg.gp4 *.pkg sce_sys/param.sfo

.PHONY: all pkg clean
