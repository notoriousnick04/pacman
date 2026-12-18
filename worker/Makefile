OO_PS4_TOOLCHAIN ?= $(HOME)/opt/orbis/OpenOrbis/PS4Toolchain
TOOLCHAIN := $(OO_PS4_TOOLCHAIN)
export OO_PS4_TOOLCHAIN := $(TOOLCHAIN)

BUILD := build

CXX := clang++
LD  := ld.lld

CXXFLAGS := --target=x86_64-pc-freebsd12-elf -O2 -fPIC -funwind-tables -std=gnu++17 \
            -isysroot $(TOOLCHAIN) -isystem $(TOOLCHAIN)/include -I ../src \
            -isystem $(TOOLCHAIN)/include/c++/v1 -include time.h
LDFLAGS  := -m elf_x86_64 -pie --script $(TOOLCHAIN)/link.x --eh-frame-hdr \
            -L$(TOOLCHAIN)/lib -lc -lkernel -lc++ $(TOOLCHAIN)/lib/crt1.o

WORKER_SRCS := $(wildcard *.cpp)
CORE_SRCS   := ../src/core/worker_ipc.cpp
OBJS        := $(addprefix $(BUILD)/,$(notdir $(WORKER_SRCS:.cpp=.o) $(CORE_SRCS:.cpp=.o)))

.PHONY: all clean

all: pacman-worker.elf

pacman-worker.elf: $(OBJS)
	$(LD) $(OBJS) -o $@ $(LDFLAGS)

$(BUILD)/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/%.o: ../src/core/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

clean:
	rm -rf $(BUILD) pacman-worker.elf
