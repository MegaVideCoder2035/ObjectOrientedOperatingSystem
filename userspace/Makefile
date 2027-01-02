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
	-I$(ROOT)/module/include -I$(ROOT)/kernel/include

.PHONY: all libc_smoke console_demo keyboard_smoke

all: $(BUILD)/libooos_userspace.a

libc_smoke: $(BUILD)/libc_smoke.elf

console_demo: $(BUILD)/console_demo.elf

keyboard_smoke: $(BUILD)/keyboard_smoke.elf

$(BUILD):
	mkdir -p $@

$(BUILD)/stdlib.o: $(ROOT)/userspace/libc/stdlib.cpp \
	$(ROOT)/userspace/include/stdlib.h \
	$(ROOT)/userspace/include/stdio.h \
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
	$(ROOT)/userspace/include/ooos/file_descriptor.h \
	$(ROOT)/userspace/include/ooos/stdio_runtime.h \
	$(ROOT)/userspace/include/ooos/terminal.h \
	$(ROOT)/userspace/include/stdlib.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD)/file_descriptor.o: $(ROOT)/userspace/libc/file_descriptor.cpp \
	$(ROOT)/userspace/include/ooos/file_descriptor.h \
	$(ROOT)/userspace/include/sys/stat.h \
	$(ROOT)/userspace/include/fcntl.h \
	$(ROOT)/userspace/include/unistd.h \
	$(ROOT)/userspace/include/errno.h \
	$(ROOT)/kernel/include/ooos/discovery_protocol.h \
	$(ROOT)/module/include/ooos/vfs_object_protocol.h \
	$(ROOT)/module/include/ooos/vfs_object_operations.h \
	$(ROOT)/userspace/include/ooos/terminal.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD)/directory.o: $(ROOT)/userspace/libc/directory.cpp \
	$(ROOT)/userspace/include/dirent.h \
	$(ROOT)/userspace/include/ooos/file_descriptor.h \
	$(ROOT)/module/include/ooos/vfs_object_operations.h \
	$(ROOT)/module/include/ooos/vfs_object_protocol.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD)/stdio.o: $(ROOT)/userspace/libc/stdio.cpp \
	$(ROOT)/userspace/include/stdio.h \
	$(ROOT)/userspace/include/errno.h \
	$(ROOT)/userspace/include/unistd.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD)/file_stream.o: $(ROOT)/userspace/libc/file_stream.cpp \
	$(ROOT)/userspace/include/stdio.h \
	$(ROOT)/userspace/include/ooos/stdio_runtime.h \
	$(ROOT)/userspace/include/fcntl.h \
	$(ROOT)/userspace/include/unistd.h \
	$(ROOT)/userspace/include/errno.h \
	$(ROOT)/userspace/include/string.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD)/terminal.o: $(ROOT)/userspace/libc/terminal.cpp \
	$(ROOT)/userspace/include/ooos/terminal.h \
	$(ROOT)/userspace/include/errno.h \
	$(ROOT)/kernel/include/ooos/discovery_protocol.h \
	$(ROOT)/module/include/ooos/virtual_terminal_protocol.h \
	$(ROOT)/module/include/ooos/native_syscall.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD)/process.o: $(ROOT)/userspace/libc/process.cpp \
	$(ROOT)/userspace/include/ooos/process.h \
	$(ROOT)/module/include/ooos/process_create_protocol.h \
	$(ROOT)/module/include/ooos/native_syscall.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD)/sleep.o: $(ROOT)/userspace/libc/sleep.cpp \
	$(ROOT)/userspace/include/ooos/sleep.h \
	$(ROOT)/userspace/include/ooos/user_syscall.h \
	$(ROOT)/module/include/ooos/native_syscall.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD)/oosh_syntax.o: $(ROOT)/userspace/oosh/syntax.cpp \
	$(ROOT)/userspace/include/ooos/oosh_syntax.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD)/oosh_allocator.o: $(ROOT)/userspace/oosh/allocator.cpp \
	$(ROOT)/userspace/include/ooos/oosh_syntax.h \
	$(ROOT)/userspace/include/stdlib.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD)/discovery_protocol.o: $(ROOT)/kernel/discovery_protocol.cpp \
	$(ROOT)/kernel/include/ooos/discovery_protocol.h \
	$(ROOT)/core/include/ooos/wire.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD)/vfs_object_protocol.o: \
	$(ROOT)/module/protocols/vfs_object_protocol.cpp \
	$(ROOT)/module/include/ooos/vfs_object_protocol.h \
	$(ROOT)/core/include/ooos/wire.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD)/vfs_object_operations.o: \
	$(ROOT)/module/protocols/vfs_object_operations.cpp \
	$(ROOT)/module/include/ooos/vfs_object_operations.h \
	$(ROOT)/core/include/ooos/wire.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD)/virtual_terminal_protocol.o: \
	$(ROOT)/module/protocols/virtual_terminal_protocol.cpp \
	$(ROOT)/module/include/ooos/virtual_terminal_protocol.h \
	$(ROOT)/core/include/ooos/wire.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD)/libc_smoke.o: $(ROOT)/userspace/examples/libc_smoke.cpp \
	$(ROOT)/userspace/include/stdlib.h \
	$(ROOT)/userspace/include/string.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD)/libc_smoke.elf: $(BUILD)/libc_smoke.o \
	$(BUILD)/libooos_userspace.a $(ROOT)/userspace/application.ld
	$(LD) -m elf_x86_64 -nostdlib -T $(ROOT)/userspace/application.ld \
		$(BUILD)/libc_smoke.o $(BUILD)/libooos_userspace.a -o $@

$(BUILD)/console_demo.o: $(ROOT)/userspace/examples/console_demo.cpp \
	$(ROOT)/userspace/include/stdio.h \
	$(ROOT)/userspace/include/ooos/sleep.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD)/console_demo.elf: $(BUILD)/console_demo.o \
	$(BUILD)/libooos_userspace.a $(ROOT)/userspace/application.ld
	$(LD) -m elf_x86_64 -nostdlib -T $(ROOT)/userspace/application.ld \
		$(BUILD)/console_demo.o $(BUILD)/libooos_userspace.a -o $@

$(BUILD)/keyboard_smoke.o: $(ROOT)/userspace/examples/keyboard_smoke.cpp \
	$(ROOT)/userspace/include/stdio.h \
	$(ROOT)/userspace/include/string.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD)/keyboard_smoke.elf: $(BUILD)/keyboard_smoke.o \
	$(BUILD)/libooos_userspace.a $(ROOT)/userspace/application.ld
	$(LD) -m elf_x86_64 -nostdlib -T $(ROOT)/userspace/application.ld \
		$(BUILD)/keyboard_smoke.o $(BUILD)/libooos_userspace.a -o $@

$(BUILD)/libooos_userspace.a: $(BUILD)/stdlib.o $(BUILD)/runtime.o \
	$(BUILD)/allocator.o $(BUILD)/startup.o $(BUILD)/crt_entry.o \
	$(BUILD)/file_descriptor.o $(BUILD)/directory.o \
	$(BUILD)/discovery_protocol.o \
	$(BUILD)/vfs_object_protocol.o $(BUILD)/vfs_object_operations.o \
	$(BUILD)/stdio.o $(BUILD)/file_stream.o $(BUILD)/terminal.o \
	$(BUILD)/virtual_terminal_protocol.o $(BUILD)/process.o \
	$(BUILD)/process_create_protocol.o $(BUILD)/sleep.o
	$(AR) rcs $@ $^

$(BUILD)/process_create_protocol.o: \
	$(ROOT)/module/protocols/process_create_protocol.cpp \
	$(ROOT)/module/include/ooos/process_create_protocol.h \
	$(ROOT)/core/include/ooos/wire.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@
