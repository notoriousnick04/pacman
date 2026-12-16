OO_PS4_TOOLCHAIN ?= $(HOME)/opt/orbis/OpenOrbis/PS4Toolchain
TOOLCHAIN := $(OO_PS4_TOOLCHAIN)

BUILD := build

CC  := clang
CXX := clang++
LD  := ld.lld

CFLAGS   := --target=x86_64-pc-freebsd12-elf -fPIC -funwind-tables -std=c++17 \
            -isysroot $(TOOLCHAIN) -isystem $(TOOLCHAIN)/include -I src
CXXFLAGS := $(CFLAGS) -isystem $(TOOLCHAIN)/include/c++/v1
LDFLAGS  := -m elf_x86_64 -pie --script $(TOOLCHAIN)/link.x --eh-frame-hdr \
            -L$(TOOLCHAIN)/lib -lc -lkernel -lc++ $(TOOLCHAIN)/lib/crt1.o

SRCS := $(shell find src -name '*.cpp')
OBJS := $(patsubst src/%.cpp,$(BUILD)/obj/%.o,$(SRCS))

.PHONY: ps4 clean

ps4: $(BUILD)/pacman.elf

$(BUILD)/pacman.elf: $(OBJS)
	@mkdir -p $(dir $@)
	$(LD) $^ -o $@ $(LDFLAGS)

$(BUILD)/obj/%.o: src/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

clean:
	rm -rf $(BUILD)
