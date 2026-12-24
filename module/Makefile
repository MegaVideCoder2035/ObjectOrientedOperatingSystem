ROOT := $(abspath ..)
TOOLCHAIN ?= $(ROOT)/toolchain/install
CC := $(TOOLCHAIN)/bin/clang
LD := $(TOOLCHAIN)/bin/ld.lld
BUILD := $(ROOT)/build/module

CXXFLAGS := -target x86_64-unknown-none-elf -std=c++20 -ffreestanding \
	-fno-builtin -fno-stack-protector -fno-pic -fno-pie -mno-red-zone \
	-mcmodel=large \
	-mno-sse -mno-mmx -mno-sse2 -fno-exceptions -fno-rtti \
	-fno-use-cxa-atexit -Wall -Wextra -Werror -O2 -g \
	-I$(ROOT)/module/include -I$(ROOT)/kernel/include -I$(ROOT)/core/include
LDFLAGS := -m elf_x86_64 -nostdlib -T $(ROOT)/module/module.ld

.PHONY: all clean

all: $(BUILD)/abi_smoke.elf $(BUILD)/discovery.elf

$(BUILD):
	mkdir -p $@

$(BUILD)/abi_smoke.o: $(ROOT)/module/Makefile \
	$(ROOT)/module/examples/abi_smoke.cpp \
	$(ROOT)/module/include/ooos/boot_image_protocol.h \
	$(ROOT)/module/include/ooos/module_smoke_protocol.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $(ROOT)/module/examples/abi_smoke.cpp -o $@

$(BUILD)/abi_smoke.elf: $(BUILD)/abi_smoke.o $(ROOT)/module/module.ld
	$(LD) $(LDFLAGS) $(BUILD)/abi_smoke.o -o $@

$(BUILD)/discovery.o: $(ROOT)/module/Makefile \
	$(ROOT)/module/services/discovery.cpp \
	$(ROOT)/module/include/ooos/discovery_registry.h \
	$(ROOT)/module/include/ooos/process_event_protocol.h \
	$(ROOT)/kernel/include/ooos/discovery_protocol.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $(ROOT)/module/services/discovery.cpp -o $@

$(BUILD)/discovery_protocol.o: $(ROOT)/module/Makefile \
	$(ROOT)/kernel/discovery_protocol.cpp \
	$(ROOT)/kernel/include/ooos/discovery_protocol.h \
	$(ROOT)/core/include/ooos/wire.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $(ROOT)/kernel/discovery_protocol.cpp -o $@

$(BUILD)/discovery.elf: $(BUILD)/discovery.o $(BUILD)/discovery_protocol.o \
	$(ROOT)/module/module.ld
	$(LD) $(LDFLAGS) $(BUILD)/discovery.o $(BUILD)/discovery_protocol.o -o $@
	@$(TOOLCHAIN)/bin/llvm-readelf -l $@ | grep -Eq '^  LOAD .* RW '

clean:
	rm -rf $(BUILD)
