OO_PS4_TOOLCHAIN ?= $(HOME)/opt/orbis/OpenOrbis/PS4Toolchain
TOOLCHAIN := $(OO_PS4_TOOLCHAIN)
TOOL      := $(TOOLCHAIN)/bin/linux
export OO_PS4_TOOLCHAIN := $(TOOLCHAIN)
export DOTNET_SYSTEM_GLOBALIZATION_INVARIANT := 1

BUILD := build

TITLE      := Pacman
APP_VERSION := $(shell sed -n 's/.*kVersion = "\([0-9.]*\)".*/\1/p' src/app_info.h)
VERSION    := $(shell echo $(APP_VERSION) | awk -F. '{printf "%02d.%02d%02d", $$1, $$2, $$3}')
TITLE_ID   := PKGM00001
CONTENT_ID := IV0000-PKGM00001_00-PACMAN0000000001

CC  := clang
CXX := clang++
LD  := ld.lld

BUILD_ID := $(shell git rev-parse --short HEAD 2>/dev/null || echo dev)

CFLAGS   := --target=x86_64-pc-freebsd12-elf -O2 -fPIC -funwind-tables -MMD -MP \
            -isysroot $(TOOLCHAIN) -isystem $(TOOLCHAIN)/include -DPACMAN_BUILD_ID=\"$(BUILD_ID)\" -I src -I third_party/cjson
CXXFLAGS := $(CFLAGS) -std=gnu++17 -isystem $(TOOLCHAIN)/include/c++/v1 -include time.h \
            -I third_party/imgui -I third_party/imgui/backends -I third_party/qrcodegen -I $(TOOLCHAIN)/include/SDL2
LDFLAGS  := -m elf_x86_64 -pie --script $(TOOLCHAIN)/link.x --eh-frame-hdr \
            -L$(TOOLCHAIN)/lib -lc -lkernel -lc++ -lSceHttp -lSceSsl -lSceBgft -lSceUserService -lSceSystemService -lSDL2 -lSceAudioOut -lScePad -lSceVideoOut -lSceSysmodule -lSceCommonDialog -lSceNet -lSceNetCtl $(TOOLCHAIN)/lib/crt1.o

SRCS := $(shell find src -name '*.cpp' -not -path 'src/platform/host/*')
OBJS := $(patsubst %.cpp,$(BUILD)/obj/%.o,$(SRCS))
IMGUI_SRCS := $(wildcard third_party/qrcodegen/*.cpp) $(wildcard third_party/imgui/*.cpp) $(filter-out third_party/imgui/backends/imgui_impl_sdlrenderer2.cpp,$(wildcard third_party/imgui/backends/*.cpp))
IMGUI_OBJS := $(patsubst %.cpp,$(BUILD)/obj/%.o,$(IMGUI_SRCS))
CSRCS := $(shell find src third_party -name '*.c')
COBJS := $(patsubst %.c,$(BUILD)/obj/%.o,$(CSRCS))

.PHONY: ps4 pkg test clean

ps4: $(BUILD)/pacman.elf

$(BUILD)/pacman.elf: $(OBJS) $(IMGUI_OBJS) $(COBJS)
	@mkdir -p $(dir $@)
	$(LD) $^ -o $@ $(LDFLAGS)

$(BUILD)/obj/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/obj/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

# ---- PKG packaging -----------------------------------------------------

PKGDIR := $(BUILD)/pkg
GP4    := $(PKGDIR)/pacman.gp4
PKG    := $(BUILD)/pacman.pkg

PKG_DEPS := $(PKGDIR)/eboot.bin \
            $(PKGDIR)/sce_sys/param.sfo \
            $(PKGDIR)/sce_sys/icon0.png
PKG_DEPS += $(patsubst pkg/%,$(PKGDIR)/%,$(shell find pkg -type f))

ASSETS := $(filter-out assets/icon0.png,$(shell find assets -type f))
PKG_DEPS += $(patsubst assets/%,$(PKGDIR)/assets/%,$(ASSETS))

# The install worker payload travels inside the PKG. It sits directly in
# assets/: create-gp4 has the sample's directory tree baked in and chokes on
# new subdirectories.
WORKER_ELF := worker/pacman-worker.elf
WORKER_SRCS := $(shell find worker -name '*.cpp') $(wildcard src/core/worker_ipc.*)

$(WORKER_ELF): $(WORKER_SRCS)
	make -C worker

$(PKGDIR)/assets/pacman-worker.elf: $(WORKER_ELF)
	@mkdir -p $(dir $@)
	cp $< $@

PKG_DEPS += $(PKGDIR)/assets/pacman-worker.elf

pkg: ps4 $(PKG)

$(PKG): $(PKG_DEPS)
	cd $(PKGDIR) && rm -f pacman.gp4 && $(TOOL)/create-gp4 -out pacman.gp4 --content-id=$(CONTENT_ID) \
		--files "$$(find . -type f ! -name pacman.gp4 | sed 's|^\./||' | tr '\n' ' ')"
	bash tools/make_pkg.sh $(GP4) $(BUILD)
	mv $(BUILD)/$(CONTENT_ID).pkg $@

$(PKGDIR)/eboot.bin: $(BUILD)/pacman.elf
	@mkdir -p $(dir $@)
	$(TOOL)/create-fself -in=$< -out=$(BUILD)/pacman.oelf --eboot $@ --paid 0x3800000000000011

$(PKGDIR)/sce_sys/param.sfo: Makefile src/app_info.h
	@mkdir -p $(dir $@)
	$(TOOL)/PkgTool.Core sfo_new $@
	$(TOOL)/PkgTool.Core sfo_setentry $@ APP_TYPE --type Integer --maxsize 4 --value 1
	$(TOOL)/PkgTool.Core sfo_setentry $@ APP_VER --type Utf8 --maxsize 8 --value '$(VERSION)'
	$(TOOL)/PkgTool.Core sfo_setentry $@ ATTRIBUTE --type Integer --maxsize 4 --value 32
	$(TOOL)/PkgTool.Core sfo_setentry $@ CATEGORY --type Utf8 --maxsize 4 --value 'gde'
	$(TOOL)/PkgTool.Core sfo_setentry $@ CONTENT_ID --type Utf8 --maxsize 48 --value '$(CONTENT_ID)'
	$(TOOL)/PkgTool.Core sfo_setentry $@ DOWNLOAD_DATA_SIZE --type Integer --maxsize 4 --value 0
	$(TOOL)/PkgTool.Core sfo_setentry $@ PARENTAL_LEVEL --type Integer --maxsize 4 --value 1
	$(TOOL)/PkgTool.Core sfo_setentry $@ SYSTEM_VER --type Integer --maxsize 4 --value 0
	$(TOOL)/PkgTool.Core sfo_setentry $@ TITLE --type Utf8 --maxsize 128 --value '$(TITLE)'
	$(TOOL)/PkgTool.Core sfo_setentry $@ TITLE_ID --type Utf8 --maxsize 12 --value '$(TITLE_ID)'
	$(TOOL)/PkgTool.Core sfo_setentry $@ VERSION --type Utf8 --maxsize 8 --value '$(VERSION)'

$(PKGDIR)/sce_sys/icon0.png: assets/icon0.png
	@mkdir -p $(dir $@)
	cp $< $@

$(PKGDIR)/%: pkg/%
	@mkdir -p $(dir $@)
	cp $< $@

$(PKGDIR)/assets/%: assets/%
	@mkdir -p $(dir $@)
	cp $< $@

-include $(OBJS:.o=.d) $(IMGUI_OBJS:.o=.d) $(COBJS:.o=.d)

clean:
	rm -rf $(BUILD)

# ---- Host tests --------------------------------------------------------

HOST_CXX      ?= g++
HOST_CXXFLAGS := -std=c++17 -O2 -Wall -Wextra -I src -I tests -I third_party/cjson
TEST_SRCS     := $(filter-out tests/host_web_preview.cpp tests/host_render_check.cpp tests/host_queue_check.cpp,$(wildcard tests/*.cpp)) $(wildcard src/core/*.cpp) src/ui/raster.cpp src/ui/flow.cpp $(wildcard src/platform/host/*.cpp) $(wildcard third_party/cjson/*.c)
TEST_BIN      := $(BUILD)/run_tests

test: $(TEST_BIN)
	./$(TEST_BIN)

$(TEST_BIN): $(TEST_SRCS) $(wildcard src/core/*.hpp) $(wildcard tests/*.hpp)
	@mkdir -p $(dir $@)
	$(HOST_CXX) $(HOST_CXXFLAGS) $(TEST_SRCS) -o $@

# ---- Host web preview (no console needed) -------------------------------

PREVIEW_BIN  := $(BUILD)/web_preview
PREVIEW_SRCS := tests/host_web_preview.cpp $(wildcard src/core/*.cpp) third_party/cjson/cJSON.c \
                src/platform/ps4/ps4_server.cpp

.PHONY: preview
preview: $(PREVIEW_BIN)
	./$(PREVIEW_BIN)

$(PREVIEW_BIN): $(PREVIEW_SRCS)
	@mkdir -p $(dir $@)
	$(HOST_CXX) $(HOST_CXXFLAGS) -DPACMAN_HOST $(PREVIEW_SRCS) -o $@
