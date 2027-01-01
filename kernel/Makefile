ROOT := $(abspath ..)
TOOLCHAIN ?= $(ROOT)/toolchain/install
CC := $(TOOLCHAIN)/bin/clang
CXX := $(TOOLCHAIN)/bin/clang++
LD := $(TOOLCHAIN)/bin/ld.lld
OBJCOPY := $(TOOLCHAIN)/bin/llvm-objcopy
HOST_CXX ?= clang++
HOST_CXXFLAGS ?= -std=c++20 -Wall -Wextra -Werror -O2

BUILD := $(ROOT)/build/kernel
ISO_ROOT := $(BUILD)/iso-root
KERNEL := $(BUILD)/kernel.elf
ISO := $(BUILD)/kernel.iso
GRUB_EARLY_CONFIG := $(BUILD)/grub-early.cfg
VIRTIO_TEST_IMAGE := $(BUILD)/virtio-test.img
OOFS_TEST_BLOCK_BYTES := 4096
OOFS_TEST_VOLUME_BLOCKS := 128
OOFS_TEST_CONFIG_START_BLOCK := $(OOFS_TEST_VOLUME_BLOCKS)
OOFS_TEST_IMAGE_BYTES := 1M
OOFS_TOOL := $(ROOT)/build/tools/oofs
OOFS_IMAGE_TEST := $(ROOT)/build/tests/integration/oofs_image_test
CONSOLE_DEMO := $(ROOT)/build/userspace/console_demo.elf
DEMO_DISK := $(BUILD)/console-demo.img
KEYBOARD_SMOKE := $(ROOT)/build/userspace/keyboard_smoke.elf
KEYBOARD_SMOKE_DISK := $(BUILD)/keyboard-smoke.img

CXXFLAGS := -target x86_64-unknown-none-elf -std=c++20 -ffreestanding -fno-builtin \
	-fno-stack-protector -fno-pic -fno-pie -mno-red-zone -mno-sse -mno-mmx \
	-mno-sse2 -fno-exceptions -fno-rtti -fno-use-cxa-atexit -Wall -Wextra \
	-Werror -O2 -g -I$(ROOT)/kernel/include -I$(ROOT)/core/include \
	-I$(ROOT)/module/include
ASFLAGS := -target x86_64-unknown-none-elf -ffreestanding -c -g
LDFLAGS := -m elf_x86_64 -nostdlib -T $(ROOT)/kernel/linker.ld

.PHONY: all iso check demo demo-check keyboard-input-check run clean FORCE

all: $(KERNEL)

$(BUILD):
	mkdir -p $@

$(GRUB_EARLY_CONFIG): $(ROOT)/kernel/Makefile | $(BUILD)
	printf 'configfile /boot/grub/grub.cfg\n' > $@

$(VIRTIO_TEST_IMAGE): FORCE | $(BUILD)
	truncate -s $(OOFS_TEST_IMAGE_BYTES) $@

FORCE:

$(OOFS_TOOL):
	$(MAKE) -C $(ROOT)/tests $(OOFS_TOOL)

$(OOFS_IMAGE_TEST):
	$(MAKE) -C $(ROOT)/tests $(OOFS_IMAGE_TEST)

$(CONSOLE_DEMO): $(ROOT)/userspace/Makefile \
	$(ROOT)/userspace/examples/console_demo.cpp \
	$(wildcard $(ROOT)/userspace/include/*.h \
		$(ROOT)/userspace/include/ooos/*.h) \
	$(wildcard $(ROOT)/userspace/libc/*.cpp)
	$(MAKE) -C $(ROOT)/userspace console_demo

$(DEMO_DISK): $(CONSOLE_DEMO) $(OOFS_TOOL) $(OOFS_IMAGE_TEST) | $(BUILD)
	truncate -s 1048576 $@
	$(OOFS_TOOL) format-range $@ 0 $(OOFS_TEST_VOLUME_BLOCKS) \
		00000000000000000000000000000021
	$(OOFS_TOOL) format-range $@ $(OOFS_TEST_CONFIG_START_BLOCK) \
		$(OOFS_TEST_VOLUME_BLOCKS) 00000000000000000000000000000022
	$(OOFS_IMAGE_TEST) seed-console $@ $(CONSOLE_DEMO)

$(KEYBOARD_SMOKE): $(ROOT)/userspace/Makefile \
	$(ROOT)/userspace/examples/keyboard_smoke.cpp \
	$(wildcard $(ROOT)/userspace/include/*.h \
		$(ROOT)/userspace/include/ooos/*.h) \
	$(wildcard $(ROOT)/userspace/libc/*.cpp)
	$(MAKE) -C $(ROOT)/userspace keyboard_smoke

$(KEYBOARD_SMOKE_DISK): $(KEYBOARD_SMOKE) $(OOFS_TOOL) $(OOFS_IMAGE_TEST) | $(BUILD)
	$(OOFS_TOOL) format $@ 128 00000000000000000000000000000022
	$(OOFS_IMAGE_TEST) seed-console $@ $(KEYBOARD_SMOKE)

$(BUILD)/boot.o: $(ROOT)/kernel/boot.S | $(BUILD)
	$(CC) $(ASFLAGS) $< -o $@

$(BUILD)/boot_info.o: $(ROOT)/kernel/boot_info.cpp \
	$(ROOT)/kernel/include/ooos/boot_info.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/iommu.o: $(ROOT)/kernel/iommu.cpp \
	$(ROOT)/kernel/include/ooos/iommu.h \
	$(ROOT)/kernel/include/ooos/pci.h \
	$(ROOT)/core/include/ooos/wire.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/pci.o: $(ROOT)/kernel/pci.cpp \
	$(ROOT)/kernel/include/ooos/pci.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/virtio_queue.o: $(ROOT)/kernel/virtio_queue.cpp \
	$(ROOT)/kernel/include/ooos/virtio_queue.h \
	$(ROOT)/core/include/ooos/object.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/kernel.o: $(ROOT)/kernel/kernel.cpp $(ROOT)/kernel/include/ooos/boot_info.h \
	$(ROOT)/kernel/include/ooos/sleep_queue.h \
	$(ROOT)/module/include/ooos/boot_image_protocol.h \
	$(ROOT)/kernel/include/ooos/elf_loader.h \
	$(ROOT)/kernel/include/ooos/module_memory_target.h \
	$(ROOT)/kernel/include/ooos/kernel_event_dispatcher.h \
	$(ROOT)/core/include/ooos/kernel_event_protocol.h \
	$(ROOT)/kernel/include/ooos/virtio_queue.h \
	$(ROOT)/core/include/ooos/wire.h \
	$(ROOT)/kernel/include/ooos/cpu.h $(ROOT)/core/include/ooos/erofs.h \
	$(ROOT)/kernel/include/ooos/erofs_boot_image.h \
	$(ROOT)/kernel/include/ooos/kernel_allocator.h \
	$(ROOT)/kernel/include/ooos/memory.h \
	$(ROOT)/kernel/include/ooos/message.h $(ROOT)/kernel/include/ooos/process_launch.h \
	$(ROOT)/kernel/include/ooos/process.h \
	$(ROOT)/kernel/include/ooos/native_messages.h \
	$(ROOT)/kernel/include/ooos/iommu.h \
	$(ROOT)/kernel/include/ooos/serial.h \
	$(ROOT)/core/include/ooos/serialization.h $(ROOT)/kernel/include/ooos/service.h \
	$(ROOT)/core/include/ooos/user_database.h \
	$(ROOT)/kernel/include/ooos/syscall.h \
	$(ROOT)/kernel/include/ooos/syscall_handler.h \
	$(ROOT)/module/include/ooos/process_create_protocol.h \
	$(ROOT)/kernel/include/ooos/vfs.h \
	$(ROOT)/module/include/ooos/mount_table.h \
	$(ROOT)/module/include/ooos/vga_text_protocol.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/vga_text_protocol.o: $(ROOT)/module/protocols/vga_text_protocol.cpp \
	$(ROOT)/module/include/ooos/vga_text_protocol.h \
	$(ROOT)/core/include/ooos/wire.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/runtime.o: $(ROOT)/core/runtime.cpp $(ROOT)/core/include/core/runtime.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/allocator.o: $(ROOT)/core/allocator.cpp $(ROOT)/core/include/core/allocator.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/kernel_allocator.o: $(ROOT)/kernel/kernel_allocator.cpp \
	$(ROOT)/kernel/include/ooos/kernel_allocator.h $(ROOT)/core/include/core/allocator.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/serial.o: $(ROOT)/kernel/serial.cpp $(ROOT)/kernel/include/ooos/serial.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/cpu.o: $(ROOT)/kernel/cpu.cpp $(ROOT)/kernel/include/ooos/cpu.h \
	$(ROOT)/kernel/include/ooos/serial.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/memory.o: $(ROOT)/kernel/memory.cpp $(ROOT)/kernel/include/ooos/memory.h \
	$(ROOT)/kernel/include/ooos/boot_info.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/object.o: $(ROOT)/core/object.cpp \
	$(ROOT)/core/include/ooos/object.h \
	$(ROOT)/core/include/ooos/permissions.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/process.o: $(ROOT)/kernel/process.cpp $(ROOT)/kernel/include/ooos/process.h \
	$(ROOT)/core/include/ooos/object.h \
	$(ROOT)/core/include/ooos/permissions.h \
	$(ROOT)/kernel/include/ooos/memory.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/sleep_queue.o: $(ROOT)/kernel/sleep_queue.cpp \
	$(ROOT)/kernel/include/ooos/sleep_queue.h \
	$(ROOT)/kernel/include/ooos/process.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/process_launch.o: $(ROOT)/kernel/process_launch.cpp \
	$(ROOT)/kernel/include/ooos/process_launch.h \
	$(ROOT)/kernel/include/ooos/process.h $(ROOT)/kernel/include/ooos/handle.h \
	$(ROOT)/core/include/ooos/wire.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/syscall_handler.o: $(ROOT)/kernel/syscall_handler.cpp \
	$(ROOT)/kernel/include/ooos/syscall_handler.h \
	$(ROOT)/module/include/ooos/process_create_protocol.h \
	$(ROOT)/kernel/include/ooos/native_messages.h \
	$(ROOT)/kernel/include/ooos/handle.h $(ROOT)/kernel/include/ooos/message.h \
	$(ROOT)/kernel/include/ooos/process.h $(ROOT)/kernel/include/ooos/syscall.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/process_create_protocol.o: \
	$(ROOT)/module/protocols/process_create_protocol.cpp \
	$(ROOT)/module/include/ooos/process_create_protocol.h \
	$(ROOT)/core/include/ooos/wire.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/timer.o: $(ROOT)/kernel/timer.cpp $(ROOT)/kernel/include/ooos/timer.h \
	$(ROOT)/kernel/include/ooos/serial.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/message.o: $(ROOT)/kernel/message.cpp $(ROOT)/kernel/include/ooos/message.h \
	$(ROOT)/core/include/ooos/object.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/handle.o: $(ROOT)/kernel/handle.cpp $(ROOT)/kernel/include/ooos/handle.h \
	$(ROOT)/kernel/include/ooos/message.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/native_messages.o: $(ROOT)/kernel/native_messages.cpp \
	$(ROOT)/kernel/include/ooos/native_messages.h \
	$(ROOT)/kernel/include/ooos/handle.h \
	$(ROOT)/kernel/include/ooos/message.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/serialization.o: $(ROOT)/core/serialization.cpp \
	$(ROOT)/core/include/ooos/serialization.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/permissions.o: $(ROOT)/core/permissions.cpp \
	$(ROOT)/core/include/ooos/permissions.h \
	$(ROOT)/core/include/ooos/serialization.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/user_database.o: $(ROOT)/core/user_database.cpp \
	$(ROOT)/core/include/ooos/user_database.h \
	$(ROOT)/core/include/ooos/permissions.h \
	$(ROOT)/core/include/ooos/serialization.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/service.o: $(ROOT)/kernel/service.cpp \
	$(ROOT)/kernel/include/ooos/service.h $(ROOT)/kernel/include/ooos/message.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/vfs_namespace.o: $(ROOT)/module/services/vfs_namespace.cpp \
	$(ROOT)/module/include/ooos/vfs_namespace.h \
	$(ROOT)/kernel/include/ooos/service.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/mount_table.o: $(ROOT)/module/services/mount_table.cpp \
	$(ROOT)/module/include/ooos/mount_table.h \
	$(ROOT)/module/include/ooos/vfs_namespace.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/filesystem.o: $(ROOT)/kernel/filesystem.cpp \
	$(ROOT)/kernel/include/ooos/filesystem.h \
	$(ROOT)/kernel/include/ooos/filesystem_driver.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/erofs_image.o: $(ROOT)/core/erofs_image.cpp \
	$(ROOT)/core/include/ooos/erofs.h \
	$(ROOT)/core/include/ooos/wire.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/elf_loader.o: $(ROOT)/kernel/elf_loader.cpp \
	$(ROOT)/kernel/include/ooos/elf_loader.h \
	$(ROOT)/kernel/include/ooos/module_abi.h \
	$(ROOT)/core/include/ooos/wire.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/module_memory_target.o: $(ROOT)/kernel/module_memory_target.cpp \
	$(ROOT)/kernel/include/ooos/module_memory_target.h \
	$(ROOT)/kernel/include/ooos/elf_loader.h \
	$(ROOT)/kernel/include/ooos/memory.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/erofs_file_system.o: $(ROOT)/kernel/erofs/erofs_file_system.cpp \
	$(ROOT)/kernel/include/ooos/erofs_file_system.h \
	$(ROOT)/core/include/ooos/erofs.h \
	$(ROOT)/kernel/include/ooos/filesystem_driver.h \
	$(ROOT)/module/include/ooos/vfs_namespace.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/mkerois: $(ROOT)/tools/mkerois.cpp | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) $< -o $@

$(ROOT)/build/module/abi_smoke.elf: $(ROOT)/module/Makefile \
	$(ROOT)/module/module.ld $(ROOT)/module/examples/abi_smoke.cpp \
	$(ROOT)/kernel/folder_protocol.cpp $(ROOT)/kernel/discovery_protocol.cpp
	$(MAKE) -C $(ROOT)/module all

$(ROOT)/build/module/discovery.elf: $(ROOT)/module/Makefile \
	$(ROOT)/module/module.ld $(ROOT)/module/services/discovery.cpp \
	$(ROOT)/module/include/ooos/discovery_registry.h \
	$(ROOT)/core/include/ooos/kernel_event_protocol.h \
	$(ROOT)/kernel/discovery_protocol.cpp
	$(MAKE) -C $(ROOT)/module all

$(ROOT)/build/module/vfs.elf: $(ROOT)/module/Makefile \
	$(ROOT)/module/module.ld $(ROOT)/module/services/vfs.cpp \
	$(ROOT)/module/include/ooos/vfs_credentials.h \
	$(ROOT)/module/protocols/filesystem_v2_protocol.cpp \
	$(ROOT)/module/services/vfs_namespace.cpp \
	$(ROOT)/module/services/mount_table.cpp
	$(MAKE) -C $(ROOT)/module all

$(ROOT)/build/module/erofs.elf: $(ROOT)/module/Makefile \
	$(ROOT)/module/module.ld $(ROOT)/module/services/erofs.cpp \
	$(ROOT)/module/protocols/filesystem_protocol.cpp
	$(MAKE) -C $(ROOT)/module all

$(ROOT)/build/module/ram_block.elf: $(ROOT)/module/Makefile \
	$(ROOT)/module/module.ld $(ROOT)/module/services/ram_block.cpp \
	$(ROOT)/module/protocols/block_protocol.cpp
	$(MAKE) -C $(ROOT)/module all

$(ROOT)/build/module/virtio_blk.elf: $(ROOT)/module/Makefile \
	$(ROOT)/module/module.ld $(ROOT)/module/services/virtio_blk.cpp \
	$(ROOT)/module/protocols/block_protocol.cpp
	$(MAKE) -C $(ROOT)/module all

$(ROOT)/build/module/oofs.elf: $(ROOT)/module/Makefile \
	$(ROOT)/module/module.ld $(ROOT)/module/services/oofs.cpp \
	$(ROOT)/module/oofs_volume.cpp $(ROOT)/module/oofs_journal.cpp \
	$(ROOT)/module/oofs_disk_format.cpp $(ROOT)/module/oofs_readonly.cpp \
	$(ROOT)/module/protocols/filesystem_v2_protocol.cpp \
	$(ROOT)/module/include/ooos/oofs_volume.h \
	$(ROOT)/module/include/ooos/oofs_journal.h \
	$(ROOT)/module/include/ooos/oofs_readonly.h
	$(MAKE) -C $(ROOT)/module all

$(ROOT)/build/module/vga_text.elf: $(ROOT)/module/Makefile \
	$(ROOT)/module/module.ld $(ROOT)/module/services/vga_text.cpp \
	$(ROOT)/module/protocols/vga_text_protocol.cpp \
	$(ROOT)/module/include/ooos/vga_text_protocol.h
	$(MAKE) -C $(ROOT)/module all

$(ROOT)/build/module/virtual_terminal.elf: $(ROOT)/module/Makefile \
	$(ROOT)/module/module.ld $(ROOT)/module/services/virtual_terminal.cpp \
	$(ROOT)/module/protocols/virtual_terminal_protocol.cpp \
	$(ROOT)/module/protocols/vga_text_protocol.cpp \
	$(ROOT)/module/include/ooos/virtual_terminal_protocol.h \
	$(ROOT)/module/include/ooos/vga_text_protocol.h
	$(MAKE) -C $(ROOT)/module all

$(ROOT)/build/userspace/libc_smoke.elf: $(ROOT)/userspace/Makefile \
	$(ROOT)/userspace/application.ld \
	$(ROOT)/userspace/examples/libc_smoke.cpp \
	$(wildcard $(ROOT)/userspace/include/*.h \
		$(ROOT)/userspace/include/ooos/*.h) \
	$(wildcard $(ROOT)/userspace/libc/*.cpp) \
	$(ROOT)/core/runtime.cpp $(ROOT)/core/allocator.cpp \
	$(ROOT)/kernel/discovery_protocol.cpp \
	$(ROOT)/kernel/include/ooos/discovery_protocol.h \
	$(ROOT)/module/protocols/vfs_object_protocol.cpp \
	$(ROOT)/module/protocols/vfs_object_operations.cpp \
	$(ROOT)/module/include/ooos/vfs_object_protocol.h \
	$(ROOT)/module/include/ooos/vfs_object_operations.h
	$(MAKE) -C $(ROOT)/userspace libc_smoke

$(ROOT)/build/tools/mkpermissions:
	$(MAKE) -C $(ROOT)/tools $(ROOT)/build/tools/mkpermissions

$(ROOT)/build/tools/mkusers:
	$(MAKE) -C $(ROOT)/tools $(ROOT)/build/tools/mkusers

$(BUILD)/permissions.oov: $(ROOT)/build/tools/mkpermissions | $(BUILD)
	$(ROOT)/build/tools/mkpermissions $@

$(BUILD)/users.oov: $(ROOT)/build/tools/mkusers | $(BUILD)
	$(ROOT)/build/tools/mkusers $@

$(BUILD)/boot.erofs: $(BUILD)/mkerois $(BUILD)/permissions.oov \
	$(BUILD)/users.oov \
	$(ROOT)/boot/etc/boot.conf \
	$(ROOT)/build/module/abi_smoke.elf $(ROOT)/build/module/discovery.elf \
	$(ROOT)/build/module/vfs.elf $(ROOT)/build/module/erofs.elf \
	$(ROOT)/build/module/ram_block.elf $(ROOT)/build/module/virtio_blk.elf \
	$(ROOT)/build/module/oofs.elf $(ROOT)/build/module/vga_text.elf \
	$(ROOT)/build/module/virtual_terminal.elf \
	$(ROOT)/build/module/keyboard.elf \
	$(ROOT)/build/module/ps2_keyboard.elf \
	$(ROOT)/build/userspace/libc_smoke.elf \
	$(ROOT)/boot/etc/input/layouts/us-qwerty.kbd
	$(BUILD)/mkerois --output $@ --file \
		etc/boot.conf=$(ROOT)/boot/etc/boot.conf --file \
		configuration/permissions.oov=$(BUILD)/permissions.oov --file \
		configuration/users.oov=$(BUILD)/users.oov --file \
		boot/abi_smoke.elf=$(ROOT)/build/module/abi_smoke.elf --file \
		boot/discovery.elf=$(ROOT)/build/module/discovery.elf --file \
		boot/vfs.elf=$(ROOT)/build/module/vfs.elf --file \
		boot/erofs.elf=$(ROOT)/build/module/erofs.elf --file \
		boot/ram_block.elf=$(ROOT)/build/module/ram_block.elf --file \
		boot/virtio_blk.elf=$(ROOT)/build/module/virtio_blk.elf --file \
		boot/oofs.elf=$(ROOT)/build/module/oofs.elf --file \
		boot/vga_text.elf=$(ROOT)/build/module/vga_text.elf --file \
		boot/virtual_terminal.elf=$(ROOT)/build/module/virtual_terminal.elf --file \
		boot/keyboard.elf=$(ROOT)/build/module/keyboard.elf --file \
		boot/ps2_keyboard.elf=$(ROOT)/build/module/ps2_keyboard.elf --file \
		etc/input/layouts/us-qwerty.kbd=$(ROOT)/boot/etc/input/layouts/us-qwerty.kbd --file \
		boot/libc_smoke.elf=$(ROOT)/build/userspace/libc_smoke.elf

$(BUILD)/boot_erofs_image.o: $(BUILD)/boot.erofs | $(BUILD)
	@printf '.section .rodata\n.balign 64\n.global kBootErofsImageStart\nkBootErofsImageStart:\n.incbin "%s"\n.global kBootErofsImageEnd\nkBootErofsImageEnd:\n' \
		"$(BUILD)/boot.erofs" > $(BUILD)/boot_erofs_image.S
	$(CC) $(ASFLAGS) $(BUILD)/boot_erofs_image.S -o $@

$(BUILD)/boot_image.o: $(ROOT)/kernel/erofs/boot_image.cpp \
	$(ROOT)/kernel/include/ooos/erofs_boot_image.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/compat_fs.o: $(ROOT)/kernel/compat_fs.cpp \
	$(ROOT)/kernel/include/ooos/compat_fs.h $(ROOT)/core/include/ooos/object.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/folder_protocol.o: $(ROOT)/kernel/folder_protocol.cpp \
	$(ROOT)/kernel/include/ooos/folder_protocol.h $(ROOT)/kernel/include/ooos/service.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/vfs.o: $(ROOT)/kernel/vfs.cpp $(ROOT)/kernel/include/ooos/vfs.h \
	$(ROOT)/core/include/ooos/erofs.h \
	$(ROOT)/kernel/include/ooos/erofs_file_system.h \
	$(ROOT)/kernel/include/ooos/filesystem_driver.h \
	$(ROOT)/module/include/ooos/mount_table.h \
	$(ROOT)/module/include/ooos/vfs_namespace.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/service_process.o: $(ROOT)/kernel/service_process.cpp \
	$(ROOT)/kernel/include/ooos/service_process.h $(ROOT)/kernel/include/ooos/service.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/kernel_event_dispatcher.o: $(ROOT)/kernel/kernel_event_dispatcher.cpp \
	$(ROOT)/kernel/include/ooos/kernel_event_dispatcher.h \
	$(ROOT)/core/include/ooos/kernel_event_protocol.h \
	$(ROOT)/kernel/include/ooos/message.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/discovery_protocol.o: $(ROOT)/kernel/discovery_protocol.cpp \
	$(ROOT)/kernel/include/ooos/discovery_protocol.h $(ROOT)/kernel/include/ooos/service.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/service_manager.o: $(ROOT)/kernel/service_manager.cpp \
	$(ROOT)/kernel/include/ooos/service_manager.h $(ROOT)/kernel/include/ooos/service.h \
	$(ROOT)/kernel/include/ooos/service_process.h $(ROOT)/kernel/include/ooos/vfs.h \
	$(ROOT)/module/include/ooos/mount_table.h \
	$(ROOT)/kernel/include/ooos/process.h $(ROOT)/kernel/include/ooos/folder_service.h \
	$(ROOT)/kernel/include/ooos/file_service.h \
	$(ROOT)/module/include/ooos/process_event_protocol.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/folder_service.o: $(ROOT)/kernel/folder_service.cpp \
	$(ROOT)/kernel/include/ooos/folder_service.h \
	$(ROOT)/kernel/include/ooos/folder_protocol.h $(ROOT)/kernel/include/ooos/vfs.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/file_protocol.o: $(ROOT)/kernel/file_protocol.cpp \
	$(ROOT)/kernel/include/ooos/file_protocol.h $(ROOT)/kernel/include/ooos/filesystem.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/file_service.o: $(ROOT)/kernel/file_service.cpp \
	$(ROOT)/kernel/include/ooos/file_service.h $(ROOT)/kernel/include/ooos/file_protocol.h \
	$(ROOT)/kernel/include/ooos/vfs.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(KERNEL): $(BUILD)/boot.o $(BUILD)/boot_info.o $(BUILD)/iommu.o $(BUILD)/pci.o $(BUILD)/virtio_queue.o $(BUILD)/kernel.o $(BUILD)/serial.o $(BUILD)/cpu.o \
	$(BUILD)/memory.o $(BUILD)/object.o $(BUILD)/process.o $(BUILD)/process_launch.o \
	$(BUILD)/timer.o $(BUILD)/sleep_queue.o $(BUILD)/message.o $(BUILD)/handle.o \
	$(BUILD)/native_messages.o $(BUILD)/syscall_handler.o \
	$(BUILD)/process_create_protocol.o \
	$(BUILD)/serialization.o $(BUILD)/permissions.o \
	$(BUILD)/user_database.o \
	$(BUILD)/service.o $(BUILD)/service_process.o \
	$(BUILD)/discovery_protocol.o \
	$(BUILD)/erofs_image.o $(BUILD)/erofs_file_system.o $(BUILD)/boot_image.o \
	$(BUILD)/elf_loader.o \
	$(BUILD)/module_memory_target.o \
	$(BUILD)/boot_erofs_image.o $(BUILD)/compat_fs.o \
	$(BUILD)/folder_protocol.o $(BUILD)/vfs_namespace.o $(BUILD)/mount_table.o \
	$(BUILD)/vfs.o $(BUILD)/service_manager.o $(BUILD)/kernel_event_dispatcher.o $(BUILD)/folder_service.o \
	$(BUILD)/file_protocol.o $(BUILD)/file_service.o $(BUILD)/runtime.o \
	$(BUILD)/vga_text_protocol.o \
	$(BUILD)/allocator.o $(BUILD)/kernel_allocator.o \
	$(BUILD)/mkerois $(BUILD)/boot.erofs $(ROOT)/kernel/linker.ld
	$(LD) $(LDFLAGS) $(BUILD)/boot.o $(BUILD)/boot_info.o $(BUILD)/iommu.o $(BUILD)/pci.o $(BUILD)/virtio_queue.o $(BUILD)/kernel.o $(BUILD)/serial.o \
		$(BUILD)/cpu.o $(BUILD)/memory.o $(BUILD)/object.o $(BUILD)/process.o \
		$(BUILD)/process_launch.o \
		$(BUILD)/timer.o $(BUILD)/sleep_queue.o $(BUILD)/message.o $(BUILD)/handle.o $(BUILD)/native_messages.o \
		$(BUILD)/syscall_handler.o \
		$(BUILD)/process_create_protocol.o \
		$(BUILD)/serialization.o $(BUILD)/permissions.o \
		$(BUILD)/user_database.o \
		$(BUILD)/service.o $(BUILD)/service_process.o \
		$(BUILD)/discovery_protocol.o \
		$(BUILD)/erofs_image.o $(BUILD)/erofs_file_system.o $(BUILD)/boot_image.o \
		$(BUILD)/elf_loader.o \
		$(BUILD)/module_memory_target.o \
		$(BUILD)/boot_erofs_image.o $(BUILD)/compat_fs.o \
		$(BUILD)/folder_protocol.o $(BUILD)/vfs_namespace.o \
		$(BUILD)/mount_table.o \
		$(BUILD)/vfs.o $(BUILD)/service_manager.o $(BUILD)/kernel_event_dispatcher.o \
		$(BUILD)/folder_service.o $(BUILD)/file_protocol.o \
		$(BUILD)/file_service.o $(BUILD)/runtime.o \
		$(BUILD)/vga_text_protocol.o $(BUILD)/allocator.o \
		$(BUILD)/kernel_allocator.o -o $@
	$(OBJCOPY) --only-keep-debug $@ $(BUILD)/kernel.debug

$(ISO): $(KERNEL) $(ROOT)/kernel/grub.cfg $(GRUB_EARLY_CONFIG)
	rm -rf $(ISO_ROOT)
	mkdir -p $(ISO_ROOT)/boot/grub
	cp $(KERNEL) $(ISO_ROOT)/boot/kernel.elf
	cp $(ROOT)/kernel/grub.cfg $(ISO_ROOT)/boot/grub/grub.cfg
	if command -v xorriso >/dev/null 2>&1; then \
		grub-mkrescue -o $@ $(ISO_ROOT); \
	else \
		grub-mkimage -O i386-pc-eltorito -d /usr/lib/grub/i386-pc \
			-p /boot/grub -c $(GRUB_EARLY_CONFIG) \
			-o $(ISO_ROOT)/boot/grub/eltorito.img \
			biosdisk iso9660 multiboot normal configfile; \
		genisoimage -quiet -R -J -b boot/grub/eltorito.img \
			-no-emul-boot -boot-load-size 4 -boot-info-table -o $@ $(ISO_ROOT); \
	fi

iso: $(ISO)

check: $(KERNEL) $(VIRTIO_TEST_IMAGE) $(OOFS_TOOL) $(OOFS_IMAGE_TEST)
	grub-file --is-x86-multiboot $<
	@$(MAKE) --no-print-directory iso
	@set -e; serial_log="$(BUILD)/qemu-serial.log"; \
	restart_log="$(BUILD)/qemu-persistent-restart.log"; \
	$(OOFS_TOOL) format-range "$(VIRTIO_TEST_IMAGE)" 0 \
		$(OOFS_TEST_VOLUME_BLOCKS) \
		00000000000000000000000000000007; \
	$(OOFS_TOOL) format-range "$(VIRTIO_TEST_IMAGE)" \
		$(OOFS_TEST_CONFIG_START_BLOCK) $(OOFS_TEST_VOLUME_BLOCKS) \
		00000000000000000000000000000008; \
	rm -f "$$serial_log"; \
	timeout 30s qemu-system-x86_64 -machine q35,accel=tcg \
		-device intel-iommu,intremap=off -m 128M \
		-boot order=d \
		-drive if=none,id=blk0,file="$(VIRTIO_TEST_IMAGE)",format=raw,cache=writeback \
		-device virtio-blk-pci,disable-legacy=on,drive=blk0,iommu_platform=on \
		-cdrom "$(ISO)" -display none \
		-serial "file:$$serial_log" -no-reboot -no-shutdown >/dev/null 2>&1 || true; \
	grep -F "OOOS: GDT and IDT installed" "$$serial_log"; \
	grep -F "OOOS: physical memory allocator initialized" "$$serial_log"; \
	grep -F "OOOS: ACPI DMAR table parsed" "$$serial_log"; \
	grep -F "OOOS: VT-d register unit probed" "$$serial_log"; \
	grep -F "OOOS: VT-d deny-all translation enabled" "$$serial_log"; \
	grep -F "OOOS: PCI virtio block device discovered" "$$serial_log"; \
	grep -F "0x0000000000000300" "$$serial_log"; \
	grep -F "OOOS: virtio PCI BAR probe and restore passed" "$$serial_log"; \
	grep -F "OOOS: virtio PCI capability regions validated" "$$serial_log"; \
	grep -F "OOOS: ring-3 virtio MMIO read passed" "$$serial_log"; \
	grep -F "OOOS: ring-3 virtio MMIO write passed" "$$serial_log"; \
	grep -F "OOOS: virtio queue DMA range rejected" "$$serial_log"; \
	grep -F "OOOS: bus mastering denied before queue validation" "$$serial_log"; \
	grep -F "OOOS: virtio queue DMA ranges validated" "$$serial_log"; \
	grep -F "OOOS: virtio bus mastering enabled after queue validation" "$$serial_log"; \
	grep -F "OOOS: ring-3 virtio-blk service launched" "$$serial_log"; \
	grep -F "OOOS: virtio block DMA context installed" "$$serial_log"; \
	grep -F "0x0000000000100000" "$$serial_log"; \
	grep -F "OOOS: ring-3 PCI config read passed" "$$serial_log"; \
	grep -F "OOOS: ring-3 device DMA page allocated" "$$serial_log"; \
	grep -F "OOOS: ring-3 device DMA page released" "$$serial_log"; \
	grep -F "OOOS: boot information smoke test passed" "$$serial_log"; \
	grep -F "OOOS: memory mapping smoke test passed" "$$serial_log"; \
	grep -F "OOOS: address space teardown smoke test passed" "$$serial_log"; \
	grep -F "OOOS: core runtime smoke test passed" "$$serial_log"; \
	grep -F "OOOS: kernel allocator smoke test passed" "$$serial_log"; \
	grep -F "OOOS: message queue smoke test passed" "$$serial_log"; \
	grep -F "OOOS: serialization smoke test passed" "$$serial_log"; \
	grep -F "OOOS: boot user database validated" "$$serial_log"; \
	grep -F "OOOS: service and folder smoke test passed" "$$serial_log"; \
	grep -F "OOOS: folder protocol smoke test passed" "$$serial_log"; \
	grep -F "OOOS: folder service smoke test passed" "$$serial_log"; \
	grep -F "OOOS: file service smoke test passed" "$$serial_log"; \
	grep -F "OOOS: compatibility filesystem smoke test passed" "$$serial_log"; \
	grep -F "OOOS: EROFS VFS smoke test passed" "$$serial_log"; \
	grep -F "OOOS: EROFS boot image smoke test passed" "$$serial_log"; \
	grep -F "OOOS: EROFS module ELF load smoke test passed" "$$serial_log"; \
	grep -F "OOOS: EROFS discovery module ELF load smoke test passed" "$$serial_log"; \
	grep -F "OOOS: ring-3 discovery received boot registrations" "$$serial_log"; \
	grep -F "OOOS: ring-3 VFS service launched" "$$serial_log"; \
	grep -F "OOOS: process exit notification sent to discovery" "$$serial_log"; \
	grep -F "OOOS: module ABI smoke process exited" "$$serial_log"; \
	grep -F "OOOS: userspace libc startup smoke passed" "$$serial_log"; \
	grep -F "OOOS: ring-3 module echo passed" "$$serial_log"; \
	grep -F "OOOS: ring-3 keyboard and PS/2 modules launched" "$$serial_log"; \
	! grep -F "OOOS: ring-3 keyboard service exited; input unavailable" "$$serial_log"; \
	! grep -F "OOOS: ring-3 PS/2 driver exited; input unavailable" "$$serial_log"; \
	grep -F "OOOS: ring-3 boot image capability read passed" "$$serial_log"; \
	grep -F "OOOS: boot service smoke test passed" "$$serial_log"; \
	grep -F "OOOS: service process smoke test passed" "$$serial_log"; \
	grep -F "OOOS: kernel service process scheduled" "$$serial_log"; \
	grep -F "OOOS: process and object smoke test passed" "$$serial_log"; \
	grep -F "OOOS: kernel online" "$$serial_log"; \
	grep -F "OOOS: native message poll dispatched" "$$serial_log"; \
	grep -F "OOOS: native message send completed" "$$serial_log"; \
	grep -F "OOOS: native message receive completed" "$$serial_log"; \
	grep -F "OOOS: native message waiter awakened" "$$serial_log"; \
	grep -F "OOOS: user process blocked waiting" "$$serial_log"; \
	grep -F "OOOS: user process exited" "$$serial_log"; \
	grep -F "OOOS: user syscall dispatched" "$$serial_log"; \
	grep -F "OOOS: user syscall returned to process" "$$serial_log"; \
	grep -F "OOOS: user process context switched" "$$serial_log"; \
	grep -F "OOOS: PIT timer initialized at 100 Hz" "$$serial_log"; \
	grep -F "OOOS: timer preempted user process" "$$serial_log"; \
	grep -F "OOOS: syscall rejected invalid message" "$$serial_log"; \
	grep -F "OOOS: syscall rejected permission" "$$serial_log"; \
	grep -F "OOOS: syscall rejected invalid handle" "$$serial_log"; \
	grep -F "OOOS: syscall rejected closed handle" "$$serial_log"; \
	grep -F "OOOS: syscall rejected unknown syscall" "$$serial_log"; \
	$(OOFS_IMAGE_TEST) verify-persistent "$(VIRTIO_TEST_IMAGE)"; \
	$(OOFS_IMAGE_TEST) verify-vfs-move "$(VIRTIO_TEST_IMAGE)"; \
	storage_check_image="$(BUILD)/oofs-storage-check.img"; \
	config_check_image="$(BUILD)/oofs-config-check.img"; \
	dd if="$(VIRTIO_TEST_IMAGE)" of="$$storage_check_image" \
		bs=$(OOFS_TEST_BLOCK_BYTES) skip=0 count=$(OOFS_TEST_VOLUME_BLOCKS) status=none; \
	$(OOFS_TOOL) check "$$storage_check_image"; \
	dd if="$(VIRTIO_TEST_IMAGE)" of="$$config_check_image" \
		bs=$(OOFS_TEST_BLOCK_BYTES) skip=$(OOFS_TEST_CONFIG_START_BLOCK) \
		count=$(OOFS_TEST_VOLUME_BLOCKS) status=none; \
	$(OOFS_TOOL) check "$$config_check_image"; \
	$(OOFS_IMAGE_TEST) verify-vfs-metadata "$$config_check_image"; \
	rm -f "$$restart_log"; \
	timeout 30s qemu-system-x86_64 -machine q35,accel=tcg \
		-device intel-iommu,intremap=off -m 128M \
		-boot order=d \
		-drive if=none,id=blk0,file="$(VIRTIO_TEST_IMAGE)",format=raw,cache=writeback \
		-device virtio-blk-pci,disable-legacy=on,drive=blk0,iommu_platform=on \
		-cdrom "$(ISO)" -display none \
		-serial "file:$$restart_log" -no-reboot -no-shutdown >/dev/null 2>&1 || true; \
	grep -F "OOOS: module ABI smoke process exited" "$$restart_log"; \
	grep -F "OOOS: userspace libc startup smoke passed" "$$restart_log"; \
	$(OOFS_IMAGE_TEST) verify-persistent "$(VIRTIO_TEST_IMAGE)"; \
	$(OOFS_IMAGE_TEST) verify-vfs-move "$(VIRTIO_TEST_IMAGE)"; \
	dd if="$(VIRTIO_TEST_IMAGE)" of="$$storage_check_image" \
		bs=$(OOFS_TEST_BLOCK_BYTES) skip=0 count=$(OOFS_TEST_VOLUME_BLOCKS) status=none; \
	$(OOFS_TOOL) check "$$storage_check_image"; \
	dd if="$(VIRTIO_TEST_IMAGE)" of="$$config_check_image" \
		bs=$(OOFS_TEST_BLOCK_BYTES) skip=$(OOFS_TEST_CONFIG_START_BLOCK) \
		count=$(OOFS_TEST_VOLUME_BLOCKS) status=none; \
	$(OOFS_TOOL) check "$$config_check_image"; \
	$(OOFS_IMAGE_TEST) verify-vfs-metadata "$$config_check_image"; \
	echo "QEMU boot check passed: $$serial_log"

demo: $(ISO) $(DEMO_DISK)
	@set -e; demo_disk_path="$$(mktemp "$(BUILD)/console-demo-run.XXXXXX.img")"; \
	cp "$(DEMO_DISK)" "$$demo_disk_path"; \
	trap 'rm -f "$$demo_disk_path"' EXIT HUP INT TERM; \
	qemu-system-x86_64 -machine q35,accel=tcg \
		-device intel-iommu,intremap=off -m 128M \
		-boot order=d \
		-drive if=none,id=blk0,file="$$demo_disk_path",format=raw,cache=writeback \
		-device virtio-blk-pci,disable-legacy=on,drive=blk0,iommu_platform=on \
		-cdrom "$(ISO)" -display curses \
		-monitor stdio \
		-serial "file:$(BUILD)/console-demo-serial.log" \
		-no-reboot -no-shutdown

demo-check: $(ISO) $(DEMO_DISK)
	@set -e; \
	demo_disk_path="$$(mktemp "$(BUILD)/console-demo-check.XXXXXX.img")"; \
	cp "$(DEMO_DISK)" "$$demo_disk_path"; \
	qemu_pid=; \
	trap 'if [ -n "$$qemu_pid" ]; then kill "$$qemu_pid" 2>/dev/null || true; fi; rm -f "$$demo_disk_path"' EXIT HUP INT TERM; \
	for boot in 1 2 3; do \
	serial_log="$(BUILD)/console-demo-check-$$boot.log"; \
	: > "$$serial_log"; \
	qemu-system-x86_64 -machine q35,accel=tcg \
		-device intel-iommu,intremap=off -m 128M \
		-boot order=d \
		-drive if=none,id=blk0,file="$$demo_disk_path",format=raw,cache=writeback \
		-device virtio-blk-pci,disable-legacy=on,drive=blk0,iommu_platform=on \
		-cdrom "$(ISO)" -display none \
		-serial "file:$$serial_log" -no-reboot -no-shutdown >/dev/null 2>&1 & \
	qemu_pid=$$!; attempt=0; \
	while [ $$attempt -lt 1800 ] && kill -0 "$$qemu_pid" 2>/dev/null; do \
		if grep -Fq "OOOS: disk ELF child exited successfully" "$$serial_log"; then break; fi; \
		sleep 0.1; attempt=$$((attempt + 1)); \
	done; \
	kill "$$qemu_pid" 2>/dev/null || true; \
	wait "$$qemu_pid" 2>/dev/null || true; \
	grep -F "OOOS: userspace libc startup smoke passed" "$$serial_log"; \
	grep -F "OOOS: disk ELF child exited successfully" "$$serial_log"; \
	done; \
	echo "QEMU virtio-blk demo and save-receipt recovery/eviction checks passed"

keyboard-input-check: $(ISO) $(KEYBOARD_SMOKE_DISK)
	@set -e; serial_log="$(BUILD)/keyboard-input-check.log"; \
	disk_path="$$(mktemp "$(BUILD)/keyboard-input-check.XXXXXX.img")"; \
	cp "$(KEYBOARD_SMOKE_DISK)" "$$disk_path"; \
	trap 'rm -f "$$disk_path"' EXIT HUP INT TERM; \
	rm -f "$$serial_log"; \
	{ sleep 12; printf 'sendkey shift-k\nsendkey e\nsendkey x\nsendkey backspace\n'; \
	  printf 'sendkey y\nsendkey s\nsendkey ret\n'; \
	  sleep 3; printf 'quit\n'; } | timeout 30s qemu-system-x86_64 \
		-machine q35,accel=tcg \
		-device intel-iommu,intremap=off -m 128M \
		-boot order=d \
		-drive if=none,id=blk0,file="$$disk_path",format=raw,cache=writeback \
		-device virtio-blk-pci,disable-legacy=on,drive=blk0,iommu_platform=on \
		-cdrom "$(ISO)" -display none -monitor stdio \
		-serial "file:$$serial_log" -no-reboot -no-shutdown \
		>/dev/null 2>&1 || true; \
	grep -F "OOOS: PS/2 IRQ1 event delivered to ring-3 driver" "$$serial_log"; \
	grep -F "OOOS: disk ELF child exited successfully" "$$serial_log"; \
	echo "QEMU disk keyboard input check passed: $$serial_log"

run: $(ISO)
	qemu-system-x86_64 -cdrom $< -serial stdio -no-reboot -no-shutdown

clean:
	rm -rf $(BUILD)
