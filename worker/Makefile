# Pacman worker payload, built with ps4-payload-sdk (freestanding).
PS4_PAYLOAD_SDK ?= $(HOME)/opt/ps4-payload-sdk
LIBPS4 := $(PS4_PAYLOAD_SDK)/libPS4
BUILD := build

CC := gcc
LD := ld

CFLAGS := -I$(LIBPS4)/include -Os -std=c11 -ffunction-sections -fdata-sections \
          -fno-builtin -nostartfiles -nostdlib -Wall -Wextra -masm=intel \
          -march=btver2 -mtune=btver2 -m64 -mabi=sysv -mcmodel=small -fpie -fPIC
LDFLAGS := -T $(LIBPS4)/linker.x --unresolved-symbols=ignore-all -u _start

SRCS := $(wildcard *.c)
OBJS := $(patsubst %.c,$(BUILD)/%.o,$(SRCS)) $(BUILD)/crt0.o

.PHONY: all clean

all: pacman-worker.elf

pacman-worker.elf: $(OBJS) $(LIBPS4)/libPS4.a
	$(LD) $(OBJS) $(LIBPS4)/libPS4.a $(LDFLAGS) -o $@

$(BUILD)/crt0.o: $(LIBPS4)/crt0.s
	@mkdir -p $(dir $@)
	$(CC) -c -o $@ $< $(CFLAGS)

$(BUILD)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -rf $(BUILD) pacman-worker.elf
