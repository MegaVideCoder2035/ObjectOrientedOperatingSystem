ROOT := $(abspath ..)
TOOLCHAIN ?= $(ROOT)/toolchain/install
CC := $(TOOLCHAIN)/bin/clang
LD := $(TOOLCHAIN)/bin/ld.lld
AR := $(TOOLCHAIN)/bin/llvm-ar
BUILD := $(ROOT)/build/userspace

CXXFLAGS := -target x86_64-unknown-none-elf -std=c++20 -ffreestanding \
	-fno-builtin -fno-stack-protector -fno-pic -fno-pie -mno-red-zone \
	-mcmodel=large \
	-mno-sse -mno-mmx -mno-sse2 -fno-exceptions -fno-rtti \
	-fno-use-cxa-atexit -Wall -Wextra -Werror -O2 -g \
	-I$(ROOT)/userspace/include -I$(ROOT)/core/include \
	-I$(ROOT)/module/include

.PHONY: all libc_smoke

all: $(BUILD)/libooos_userspace.a

libc_smoke: $(BUILD)/libc_smoke.elf

$(BUILD):
	mkdir -p $@

$(BUILD)/stdlib.o: $(ROOT)/userspace/libc/stdlib.cpp \
	$(ROOT)/userspace/include/stdlib.h \
	$(ROOT)/userspace/include/errno.h \
	$(ROOT)/core/include/core/allocator.h \
	$(ROOT)/module/include/ooos/native_syscall.h \
	$(ROOT)/userspace/include/ooos/user_syscall.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD)/runtime.o: $(ROOT)/core/runtime.cpp \
	$(ROOT)/core/include/core/runtime.h \
	$(ROOT)/userspace/include/string.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD)/allocator.o: $(ROOT)/core/allocator.cpp \
	$(ROOT)/core/include/core/allocator.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD)/startup.o: $(ROOT)/userspace/libc/startup.cpp \
	$(ROOT)/userspace/include/ooos/user_startup.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD)/crt_entry.o: $(ROOT)/userspace/libc/crt_entry.cpp \
	$(ROOT)/userspace/include/ooos/user_startup.h \
	$(ROOT)/userspace/include/stdlib.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD)/libc_smoke.o: $(ROOT)/userspace/examples/libc_smoke.cpp \
	$(ROOT)/userspace/include/stdlib.h \
	$(ROOT)/userspace/include/string.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD)/libc_smoke.elf: $(BUILD)/libc_smoke.o \
	$(BUILD)/libooos_userspace.a $(ROOT)/userspace/application.ld
	$(LD) -m elf_x86_64 -nostdlib -T $(ROOT)/userspace/application.ld \
		$(BUILD)/libc_smoke.o $(BUILD)/libooos_userspace.a -o $@

$(BUILD)/libooos_userspace.a: $(BUILD)/stdlib.o $(BUILD)/runtime.o \
	$(BUILD)/allocator.o $(BUILD)/startup.o $(BUILD)/crt_entry.o
	$(AR) rcs $@ $^
