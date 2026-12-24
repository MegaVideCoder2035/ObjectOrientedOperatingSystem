ROOT := $(abspath ..)
TOOLCHAIN ?= $(ROOT)/toolchain/install
CC := $(TOOLCHAIN)/bin/clang
LD := $(TOOLCHAIN)/bin/ld.lld
BUILD := $(ROOT)/build/module

CXXFLAGS := -target x86_64-unknown-none-elf -std=c++20 -ffreestanding \
	-fno-builtin -fno-stack-protector -fno-pic -fno-pie -mno-red-zone \
	-mno-sse -mno-mmx -mno-sse2 -fno-exceptions -fno-rtti \
	-fno-use-cxa-atexit -Wall -Wextra -Werror -O2 -g \
	-I$(ROOT)/module/include
LDFLAGS := -m elf_x86_64 -nostdlib -T $(ROOT)/module/module.ld

.PHONY: all clean

all: $(BUILD)/abi_smoke.elf

$(BUILD):
	mkdir -p $@

$(BUILD)/abi_smoke.o: $(ROOT)/module/examples/abi_smoke.cpp \
	$(ROOT)/module/include/ooos/module_smoke_protocol.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD)/abi_smoke.elf: $(BUILD)/abi_smoke.o $(ROOT)/module/module.ld
	$(LD) $(LDFLAGS) $(BUILD)/abi_smoke.o -o $@

clean:
	rm -rf $(BUILD)
