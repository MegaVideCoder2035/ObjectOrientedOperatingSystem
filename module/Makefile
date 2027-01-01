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

all: $(BUILD)/abi_smoke.elf $(BUILD)/discovery.elf $(BUILD)/vfs.elf \
	$(BUILD)/erofs.elf $(BUILD)/ram_block.elf $(BUILD)/virtio_blk.elf \
	$(BUILD)/oofs.elf $(BUILD)/vga_text.elf \
	$(BUILD)/virtual_terminal.elf \
	$(BUILD)/keyboard.elf $(BUILD)/ps2_keyboard.elf \
	$(BUILD)/filesystem_protocol.o $(BUILD)/vfs_file_protocol.o \
	$(BUILD)/vfs_object_protocol.o $(BUILD)/vfs_object_operations.o \
	$(BUILD)/vfs_object_dispatcher.o \
	$(BUILD)/filesystem_v2_protocol.o \
	$(BUILD)/oofs_journal.o \
	$(BUILD)/oofs_disk_format.o \
	$(BUILD)/oofs_readonly.o \
	$(BUILD)/oofs_volume.o \
	$(BUILD)/vga_text_protocol.o \
	$(BUILD)/virtual_terminal_protocol.o \
	$(BUILD)/keyboard_layout.o \
	$(BUILD)/keyboard_protocol.o \
	$(BUILD)/process_create_protocol.o \
	$(BUILD)/block_protocol.o

$(BUILD)/process_create_protocol.o: \
	$(ROOT)/module/protocols/process_create_protocol.cpp \
	$(ROOT)/module/include/ooos/process_create_protocol.h \
	$(ROOT)/core/include/ooos/wire.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD)/vga_text_protocol.o: $(ROOT)/module/protocols/vga_text_protocol.cpp \
	$(ROOT)/module/include/ooos/vga_text_protocol.h \
	$(ROOT)/core/include/ooos/wire.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD)/virtual_terminal_protocol.o: \
	$(ROOT)/module/protocols/virtual_terminal_protocol.cpp \
	$(ROOT)/module/include/ooos/virtual_terminal_protocol.h \
	$(ROOT)/core/include/ooos/wire.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD)/keyboard_layout.o: $(ROOT)/module/keyboard_layout.cpp \
	$(ROOT)/module/include/ooos/keyboard_layout.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD)/keyboard_protocol.o: $(ROOT)/module/keyboard_protocol.cpp \
	$(ROOT)/module/include/ooos/keyboard_protocol.h \
	$(ROOT)/module/include/ooos/keyboard_layout.h \
	$(ROOT)/core/include/ooos/wire.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD)/keyboard.o: $(ROOT)/module/services/keyboard.cpp \
	$(ROOT)/module/include/ooos/keyboard_protocol.h \
	$(ROOT)/module/include/ooos/vfs_file_protocol.h \
	$(ROOT)/kernel/include/ooos/discovery_protocol.h \
	$(ROOT)/module/include/ooos/native_syscall.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD)/keyboard.elf: $(BUILD)/keyboard.o $(BUILD)/keyboard_layout.o \
	$(BUILD)/keyboard_protocol.o $(BUILD)/vfs_file_protocol.o \
	$(BUILD)/discovery_protocol.o $(BUILD)/erofs_runtime.o \
	$(ROOT)/module/module.ld
	$(LD) $(LDFLAGS) $(BUILD)/keyboard.o $(BUILD)/keyboard_layout.o \
		$(BUILD)/keyboard_protocol.o $(BUILD)/vfs_file_protocol.o \
		$(BUILD)/discovery_protocol.o $(BUILD)/erofs_runtime.o -o $@
	@$(TOOLCHAIN)/bin/llvm-readelf -l $@ | grep -Eq '^  LOAD .* RW '

$(BUILD)/ps2_keyboard.o: $(ROOT)/module/services/ps2_keyboard.cpp \
	$(ROOT)/module/include/ooos/keyboard_protocol.h \
	$(ROOT)/core/include/ooos/kernel_event_protocol.h \
	$(ROOT)/kernel/include/ooos/discovery_protocol.h \
	$(ROOT)/module/include/ooos/native_syscall.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD)/ps2_keyboard.elf: $(BUILD)/ps2_keyboard.o \
	$(BUILD)/keyboard_protocol.o $(BUILD)/discovery_protocol.o \
	$(BUILD)/erofs_runtime.o $(ROOT)/module/module.ld
	$(LD) $(LDFLAGS) $< $(BUILD)/keyboard_protocol.o \
		$(BUILD)/discovery_protocol.o $(BUILD)/erofs_runtime.o -o $@
	@$(TOOLCHAIN)/bin/llvm-readelf -l $@ | grep -Eq '^  LOAD .* RW '

$(BUILD)/vga_text.o: $(ROOT)/module/services/vga_text.cpp \
	$(ROOT)/module/include/ooos/vga_text_protocol.h \
	$(ROOT)/kernel/include/ooos/discovery_protocol.h \
	$(ROOT)/module/include/ooos/native_syscall.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD)/vga_text.elf: $(BUILD)/vga_text.o \
	$(BUILD)/vga_text_protocol.o $(BUILD)/discovery_protocol.o \
	$(BUILD)/erofs_runtime.o $(ROOT)/module/module.ld
	$(LD) $(LDFLAGS) $(BUILD)/vga_text.o \
		$(BUILD)/vga_text_protocol.o $(BUILD)/discovery_protocol.o \
		$(BUILD)/erofs_runtime.o -o $@
	@$(TOOLCHAIN)/bin/llvm-readelf -l $@ | grep -Eq '^  LOAD .* RW '

$(BUILD)/virtual_terminal.o: $(ROOT)/module/services/virtual_terminal.cpp \
	$(ROOT)/module/include/ooos/virtual_terminal_protocol.h \
	$(ROOT)/module/include/ooos/keyboard_protocol.h \
	$(ROOT)/module/include/ooos/vga_text_protocol.h \
	$(ROOT)/kernel/include/ooos/discovery_protocol.h \
	$(ROOT)/module/include/ooos/native_syscall.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD)/virtual_terminal.elf: $(BUILD)/virtual_terminal.o \
	$(BUILD)/virtual_terminal_protocol.o $(BUILD)/vga_text_protocol.o \
	$(BUILD)/keyboard_protocol.o \
	$(BUILD)/discovery_protocol.o $(BUILD)/erofs_runtime.o \
	$(ROOT)/module/module.ld
	$(LD) $(LDFLAGS) $(BUILD)/virtual_terminal.o \
		$(BUILD)/virtual_terminal_protocol.o $(BUILD)/vga_text_protocol.o \
		$(BUILD)/keyboard_protocol.o \
		$(BUILD)/discovery_protocol.o $(BUILD)/erofs_runtime.o -o $@
	@$(TOOLCHAIN)/bin/llvm-readelf -l $@ | grep -Eq '^  LOAD .* RW '

$(BUILD)/block_protocol.o: $(ROOT)/module/protocols/block_protocol.cpp \
	$(ROOT)/module/include/ooos/block_protocol.h \
	$(ROOT)/core/include/ooos/wire.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD)/oofs_journal.o: $(ROOT)/module/oofs_journal.cpp \
	$(ROOT)/module/include/ooos/oofs_journal.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD)/oofs_disk_format.o: $(ROOT)/module/oofs_disk_format.cpp \
	$(ROOT)/module/include/ooos/oofs_disk_format.h \
	$(ROOT)/core/include/ooos/wire.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD)/oofs_readonly.o: $(ROOT)/module/oofs_readonly.cpp \
	$(ROOT)/module/include/ooos/oofs_readonly.h \
	$(ROOT)/module/include/ooos/oofs_disk_format.h \
	$(ROOT)/core/include/ooos/wire.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD)/oofs_volume.o: $(ROOT)/module/oofs_volume.cpp \
	$(ROOT)/module/include/ooos/oofs_volume.h \
	$(ROOT)/module/include/ooos/oofs_journal.h \
	$(ROOT)/module/include/ooos/oofs_readonly.h \
	$(ROOT)/module/include/ooos/oofs_disk_format.h \
	$(ROOT)/core/include/ooos/wire.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD)/core_allocator.o: $(ROOT)/core/allocator.cpp \
	$(ROOT)/core/include/core/allocator.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD):
	mkdir -p $@

$(BUILD)/abi_smoke.o: $(ROOT)/module/Makefile \
	$(ROOT)/module/examples/abi_smoke.cpp \
	$(ROOT)/module/include/ooos/block_protocol.h \
	$(ROOT)/module/include/ooos/filesystem_protocol.h \
	$(ROOT)/module/include/ooos/vfs_file_protocol.h \
	$(ROOT)/module/include/ooos/vfs_object_protocol.h \
	$(ROOT)/module/include/ooos/vfs_object_operations.h \
	$(ROOT)/module/include/ooos/filesystem_v2_protocol.h \
	$(ROOT)/module/include/ooos/boot_image_protocol.h \
	$(ROOT)/kernel/include/ooos/discovery_protocol.h \
	$(ROOT)/kernel/include/ooos/folder_protocol.h \
	$(ROOT)/module/include/ooos/module_smoke_protocol.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $(ROOT)/module/examples/abi_smoke.cpp -o $@

$(BUILD)/abi_smoke.elf: $(BUILD)/abi_smoke.o $(BUILD)/discovery_protocol.o \
	$(BUILD)/folder_protocol.o $(BUILD)/filesystem_protocol.o \
	$(BUILD)/filesystem_v2_protocol.o \
	$(BUILD)/vfs_file_protocol.o $(BUILD)/vfs_object_protocol.o \
	$(BUILD)/vfs_object_operations.o \
	$(BUILD)/block_protocol.o \
	$(BUILD)/erofs_runtime.o \
	$(ROOT)/module/module.ld
	$(LD) $(LDFLAGS) $(BUILD)/abi_smoke.o $(BUILD)/discovery_protocol.o \
		$(BUILD)/folder_protocol.o $(BUILD)/filesystem_protocol.o \
		$(BUILD)/filesystem_v2_protocol.o \
		$(BUILD)/vfs_file_protocol.o $(BUILD)/vfs_object_protocol.o \
		$(BUILD)/vfs_object_operations.o \
		$(BUILD)/block_protocol.o \
		$(BUILD)/erofs_runtime.o -o $@

$(BUILD)/discovery.o: $(ROOT)/module/Makefile \
	$(ROOT)/module/services/discovery.cpp \
	$(ROOT)/module/include/ooos/discovery_registry.h \
	$(ROOT)/core/include/ooos/kernel_event_protocol.h \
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

$(BUILD)/vfs.o: $(ROOT)/module/Makefile $(ROOT)/module/services/vfs.cpp \
	$(ROOT)/core/include/core/allocator.h \
	$(ROOT)/core/include/ooos/request_fingerprint.h \
	$(ROOT)/module/include/ooos/vfs_namespace.h \
	$(ROOT)/module/include/ooos/mount_table.h \
	$(ROOT)/module/include/ooos/filesystem_protocol.h \
	$(ROOT)/module/include/ooos/filesystem_v2_protocol.h \
	$(ROOT)/module/include/ooos/vfs_file_protocol.h \
	$(ROOT)/module/include/ooos/vfs_object_operations.h \
	$(ROOT)/module/include/ooos/vfs_object_protocol.h \
	$(ROOT)/module/include/ooos/vfs_object_dispatcher.h \
	$(ROOT)/module/include/ooos/vfs_credentials.h \
	$(ROOT)/core/include/ooos/permissions.h \
	$(ROOT)/core/include/ooos/serialization.h \
	$(ROOT)/core/include/ooos/user_database.h \
	$(ROOT)/core/include/ooos/kernel_event_protocol.h \
	$(ROOT)/kernel/include/ooos/folder_protocol.h \
	$(ROOT)/kernel/include/ooos/discovery_protocol.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $(ROOT)/module/services/vfs.cpp -o $@

$(BUILD)/vfs_namespace.o: $(ROOT)/module/services/vfs_namespace.cpp \
	$(ROOT)/module/include/ooos/vfs_namespace.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD)/mount_table.o: $(ROOT)/module/services/mount_table.cpp \
	$(ROOT)/module/include/ooos/mount_table.h \
	$(ROOT)/module/include/ooos/vfs_namespace.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD)/filesystem_protocol.o: $(ROOT)/module/protocols/filesystem_protocol.cpp \
	$(ROOT)/module/include/ooos/filesystem_protocol.h \
	$(ROOT)/core/include/ooos/wire.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD)/filesystem_v2_protocol.o: \
	$(ROOT)/module/protocols/filesystem_v2_protocol.cpp \
	$(ROOT)/module/include/ooos/filesystem_v2_protocol.h \
	$(ROOT)/core/include/ooos/serialization.h \
	$(ROOT)/core/include/ooos/wire.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD)/vfs_file_protocol.o: $(ROOT)/module/protocols/vfs_file_protocol.cpp \
	$(ROOT)/module/include/ooos/vfs_file_protocol.h \
	$(ROOT)/module/include/ooos/filesystem_protocol.h \
	$(ROOT)/core/include/ooos/wire.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD)/vfs_object_protocol.o: $(ROOT)/module/protocols/vfs_object_protocol.cpp \
	$(ROOT)/module/include/ooos/vfs_object_protocol.h \
	$(ROOT)/core/include/ooos/wire.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD)/vfs_object_operations.o: \
	$(ROOT)/module/protocols/vfs_object_operations.cpp \
	$(ROOT)/module/include/ooos/vfs_object_operations.h \
	$(ROOT)/module/include/ooos/vfs_object_protocol.h \
	$(ROOT)/core/include/ooos/wire.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD)/vfs_object_dispatcher.o: \
	$(ROOT)/module/services/vfs_object_dispatcher.cpp \
	$(ROOT)/module/include/ooos/vfs_object_dispatcher.h \
	$(ROOT)/module/include/ooos/vfs_object_protocol.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD)/erofs_runtime.o: $(ROOT)/core/runtime.cpp \
	$(ROOT)/core/include/core/runtime.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD)/serialization.o: $(ROOT)/core/serialization.cpp \
	$(ROOT)/core/include/ooos/serialization.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD)/permissions.o: $(ROOT)/core/permissions.cpp \
	$(ROOT)/core/include/ooos/permissions.h \
	$(ROOT)/core/include/ooos/serialization.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD)/object.o: $(ROOT)/core/object.cpp \
	$(ROOT)/core/include/ooos/object.h \
	$(ROOT)/core/include/ooos/permissions.h \
	$(ROOT)/core/include/ooos/serialization.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD)/user_database.o: $(ROOT)/core/user_database.cpp \
	$(ROOT)/core/include/ooos/user_database.h \
	$(ROOT)/core/include/ooos/permissions.h \
	$(ROOT)/core/include/ooos/serialization.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD)/folder_protocol.o: $(ROOT)/kernel/folder_protocol.cpp \
	$(ROOT)/kernel/include/ooos/folder_protocol.h \
	$(ROOT)/core/include/ooos/wire.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $< -o $@

$(BUILD)/vfs.elf: $(BUILD)/vfs.o $(BUILD)/vfs_namespace.o \
	$(BUILD)/mount_table.o $(BUILD)/folder_protocol.o \
	$(BUILD)/discovery_protocol.o $(BUILD)/filesystem_protocol.o \
	$(BUILD)/vfs_file_protocol.o $(BUILD)/vfs_object_protocol.o \
	$(BUILD)/vfs_object_operations.o $(BUILD)/vfs_object_dispatcher.o \
	$(BUILD)/filesystem_v2_protocol.o \
	$(BUILD)/permissions.o $(BUILD)/object.o $(BUILD)/user_database.o \
	$(BUILD)/serialization.o $(BUILD)/core_allocator.o \
	$(BUILD)/erofs_runtime.o \
	$(ROOT)/module/module.ld
	$(LD) $(LDFLAGS) $(BUILD)/vfs.o $(BUILD)/vfs_namespace.o \
		$(BUILD)/mount_table.o $(BUILD)/folder_protocol.o \
		$(BUILD)/discovery_protocol.o $(BUILD)/filesystem_protocol.o \
		$(BUILD)/vfs_file_protocol.o $(BUILD)/vfs_object_protocol.o \
		$(BUILD)/vfs_object_operations.o $(BUILD)/vfs_object_dispatcher.o \
		$(BUILD)/filesystem_v2_protocol.o \
		$(BUILD)/permissions.o $(BUILD)/object.o $(BUILD)/user_database.o \
		$(BUILD)/serialization.o $(BUILD)/core_allocator.o \
		$(BUILD)/erofs_runtime.o -o $@
	@$(TOOLCHAIN)/bin/llvm-readelf -l $@ | grep -Eq '^  LOAD .* RW '

$(BUILD)/erofs.o: $(ROOT)/module/Makefile $(ROOT)/module/services/erofs.cpp \
	$(ROOT)/module/include/ooos/boot_image_protocol.h \
	$(ROOT)/module/include/ooos/filesystem_protocol.h \
	$(ROOT)/core/include/ooos/erofs.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $(ROOT)/module/services/erofs.cpp -o $@

$(BUILD)/erofs.elf: $(BUILD)/erofs.o $(BUILD)/filesystem_protocol.o \
	$(BUILD)/discovery_protocol.o $(ROOT)/core/erofs_image.cpp \
	$(BUILD)/erofs_runtime.o $(ROOT)/module/module.ld
	$(CC) $(CXXFLAGS) -c $(ROOT)/core/erofs_image.cpp -o $(BUILD)/erofs_image.o
	$(LD) $(LDFLAGS) $(BUILD)/erofs.o $(BUILD)/filesystem_protocol.o \
		$(BUILD)/discovery_protocol.o $(BUILD)/erofs_image.o \
		$(BUILD)/erofs_runtime.o -o $@
	@$(TOOLCHAIN)/bin/llvm-readelf -l $@ | grep -Eq '^  LOAD .* RW '

$(BUILD)/ram_block.o: $(ROOT)/module/Makefile \
	$(ROOT)/module/services/ram_block.cpp \
	$(ROOT)/module/include/ooos/block_protocol.h \
	$(ROOT)/kernel/include/ooos/discovery_protocol.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $(ROOT)/module/services/ram_block.cpp -o $@

$(BUILD)/ram_block.elf: $(BUILD)/ram_block.o $(BUILD)/block_protocol.o \
	$(BUILD)/discovery_protocol.o $(BUILD)/erofs_runtime.o \
	$(ROOT)/module/module.ld
	$(LD) $(LDFLAGS) $(BUILD)/ram_block.o $(BUILD)/block_protocol.o \
		$(BUILD)/discovery_protocol.o $(BUILD)/erofs_runtime.o -o $@
	@$(TOOLCHAIN)/bin/llvm-readelf -l $@ | grep -Eq '^  LOAD .* RW '

$(BUILD)/virtio_blk.o: $(ROOT)/module/Makefile \
	$(ROOT)/module/services/virtio_blk.cpp \
	$(ROOT)/module/include/ooos/block_protocol.h \
	$(ROOT)/kernel/include/ooos/discovery_protocol.h \
	$(ROOT)/module/include/ooos/native_syscall.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $(ROOT)/module/services/virtio_blk.cpp -o $@

$(BUILD)/virtio_blk.elf: $(BUILD)/virtio_blk.o $(BUILD)/block_protocol.o \
	$(BUILD)/discovery_protocol.o $(BUILD)/erofs_runtime.o \
	$(ROOT)/module/module.ld
	$(LD) $(LDFLAGS) $(BUILD)/virtio_blk.o $(BUILD)/block_protocol.o \
		$(BUILD)/discovery_protocol.o $(BUILD)/erofs_runtime.o -o $@
	@$(TOOLCHAIN)/bin/llvm-readelf -l $@ | grep -Eq '^  LOAD .* RW '

$(BUILD)/oofs.o: $(ROOT)/module/Makefile $(ROOT)/module/services/oofs.cpp \
	$(ROOT)/module/include/ooos/oofs_volume.h \
	$(ROOT)/module/include/ooos/oofs_readonly.h \
	$(ROOT)/module/include/ooos/filesystem_v2_protocol.h \
	$(ROOT)/module/include/ooos/block_protocol.h \
	$(ROOT)/core/include/ooos/kernel_event_protocol.h \
	$(ROOT)/core/include/core/allocator.h | $(BUILD)
	$(CC) $(CXXFLAGS) -c $(ROOT)/module/services/oofs.cpp -o $@

$(BUILD)/oofs.elf: $(BUILD)/oofs.o $(BUILD)/filesystem_v2_protocol.o \
	$(BUILD)/discovery_protocol.o $(BUILD)/block_protocol.o \
	$(BUILD)/oofs_readonly.o $(BUILD)/oofs_disk_format.o \
	$(BUILD)/oofs_volume.o \
	$(BUILD)/oofs_journal.o \
	$(BUILD)/serialization.o $(BUILD)/core_allocator.o \
	$(BUILD)/erofs_runtime.o \
	$(ROOT)/module/module.ld
	$(LD) $(LDFLAGS) $(BUILD)/oofs.o $(BUILD)/filesystem_v2_protocol.o \
		$(BUILD)/discovery_protocol.o $(BUILD)/block_protocol.o \
		$(BUILD)/oofs_readonly.o $(BUILD)/oofs_disk_format.o \
		$(BUILD)/oofs_volume.o \
		$(BUILD)/oofs_journal.o \
		$(BUILD)/serialization.o $(BUILD)/core_allocator.o \
		$(BUILD)/erofs_runtime.o -o $@
	@$(TOOLCHAIN)/bin/llvm-readelf -l $@ | grep -Eq '^  LOAD .* RW '

clean:
	rm -rf $(BUILD)
