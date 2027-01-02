ROOT := $(abspath ..)
BUILD := $(ROOT)/build/tests
HOST_CXX ?= clang++
HOST_CXXFLAGS ?= -std=c++20 -Wall -Wextra -Werror -O2 -fno-builtin \
	-I$(ROOT)/core/include -I$(ROOT)/kernel/include -I$(ROOT)/module/include \
	-I$(ROOT)/tests/unit

SHARED_OBJECTS := $(BUILD)/runtime.o $(BUILD)/allocator.o \
	$(BUILD)/serialization.o $(BUILD)/folder_protocol.o \
	$(BUILD)/file_protocol.o $(BUILD)/discovery_protocol.o \
	$(BUILD)/discovery_service.o $(BUILD)/object.o \
	$(BUILD)/permissions.o $(BUILD)/user_database.o $(BUILD)/message.o \
	$(BUILD)/handle.o $(BUILD)/native_messages.o $(BUILD)/process.o \
	$(BUILD)/process_launch.o $(BUILD)/syscall_handler.o \
	$(BUILD)/sleep_queue.o \
	$(BUILD)/process_create_protocol.o \
	$(BUILD)/service_process.o $(BUILD)/service.o $(BUILD)/vfs_namespace.o \
	$(BUILD)/mount_table.o $(BUILD)/filesystem.o $(BUILD)/erofs_image.o \
	$(BUILD)/erofs_file_system.o \
	$(BUILD)/vfs.o $(BUILD)/folder_service.o $(BUILD)/file_service.o \
	$(BUILD)/service_manager.o $(BUILD)/process_stubs.o
SHARED_OBJECTS += $(BUILD)/kernel_event_dispatcher.o

SHARED_OBJECTS += $(BUILD)/filesystem_protocol.o
SHARED_OBJECTS += $(BUILD)/filesystem_v2_protocol.o
SHARED_OBJECTS += $(BUILD)/vfs_file_protocol.o
SHARED_OBJECTS += $(BUILD)/vfs_object_protocol.o
SHARED_OBJECTS += $(BUILD)/vfs_object_operations.o
SHARED_OBJECTS += $(BUILD)/vfs_object_dispatcher.o
SHARED_OBJECTS += $(BUILD)/block_protocol.o
SHARED_OBJECTS += $(BUILD)/oofs_disk_format.o
SHARED_OBJECTS += $(BUILD)/oofs_readonly.o
SHARED_OBJECTS += $(BUILD)/oofs_journal.o
SHARED_OBJECTS += $(BUILD)/oofs_volume.o

SHARED_OBJECTS += $(BUILD)/elf_loader.o $(BUILD)/module_memory_target.o
SHARED_OBJECTS += $(BUILD)/iommu.o
SHARED_OBJECTS += $(BUILD)/pci.o
SHARED_OBJECTS += $(BUILD)/virtio_queue.o
SHARED_OBJECTS += $(BUILD)/keyboard_layout.o
SHARED_OBJECTS += $(BUILD)/keyboard_protocol.o
SHARED_OBJECTS += $(BUILD)/virtual_terminal_protocol.o

TEST_SOURCES := $(wildcard $(ROOT)/tests/unit/core/*_test.cpp) \
	$(wildcard $(ROOT)/tests/unit/userspace/*_test.cpp) \
	$(wildcard $(ROOT)/tests/unit/userspace/*_test.cpp) \
	$(wildcard $(ROOT)/tests/unit/serialization/*_test.cpp) \
	$(wildcard $(ROOT)/tests/unit/protocol/*_test.cpp) \
	$(wildcard $(ROOT)/tests/unit/storage/*_test.cpp) \
	$(wildcard $(ROOT)/tests/unit/object/*_test.cpp) \
	$(wildcard $(ROOT)/tests/unit/kernel/*_test.cpp)
TEST_BINARIES := $(patsubst $(ROOT)/tests/unit/%.cpp,$(BUILD)/%,$(TEST_SOURCES))
OOFS_TOOL := $(ROOT)/build/tools/oofs
OOFS_IMAGE_TEST := $(BUILD)/integration/oofs_image_test
OOFS_BITMAP_GROUP_BLOCKS := 32640
OOFS_BITMAP_INDEX_LEAF_CAPACITY := 253

.PHONY: test clean

test: $(TEST_BINARIES) $(OOFS_IMAGE_TEST) $(OOFS_TOOL)
	@set -e; for binary in $(TEST_BINARIES); do \
		echo "RUN $$binary"; \
		"$$binary"; \
	done; \
	$(OOFS_TOOL) format $(BUILD)/oofs-integration.img 128 \
		00000000000000000000000000000001; \
	$(OOFS_IMAGE_TEST) write $(BUILD)/oofs-integration.img; \
	$(OOFS_IMAGE_TEST) verify $(BUILD)/oofs-integration.img; \
	$(OOFS_TOOL) check $(BUILD)/oofs-integration.img; \
	$(OOFS_TOOL) format $(BUILD)/oofs-metadata.img 32 \
		00000000000000000000000000000009; \
	$(OOFS_IMAGE_TEST) metadata-write $(BUILD)/oofs-metadata.img; \
	$(OOFS_IMAGE_TEST) metadata-verify $(BUILD)/oofs-metadata.img; \
	$(OOFS_TOOL) check $(BUILD)/oofs-metadata.img; \
	$(OOFS_IMAGE_TEST) metadata-remove $(BUILD)/oofs-metadata.img; \
	$(OOFS_TOOL) check $(BUILD)/oofs-metadata.img; \
	$(OOFS_TOOL) format $(BUILD)/oofs-before-marker.img 32 \
		00000000000000000000000000000002; \
	$(OOFS_IMAGE_TEST) prepare-fault $(BUILD)/oofs-before-marker.img; \
	$(OOFS_IMAGE_TEST) interrupt-before $(BUILD)/oofs-before-marker.img; \
	$(OOFS_IMAGE_TEST) verify-old $(BUILD)/oofs-before-marker.img; \
	$(OOFS_TOOL) check $(BUILD)/oofs-before-marker.img; \
	$(OOFS_TOOL) format $(BUILD)/oofs-after-marker.img 32 \
		00000000000000000000000000000003; \
	$(OOFS_IMAGE_TEST) prepare-fault $(BUILD)/oofs-after-marker.img; \
	$(OOFS_IMAGE_TEST) interrupt-after $(BUILD)/oofs-after-marker.img; \
	$(OOFS_IMAGE_TEST) verify-new $(BUILD)/oofs-after-marker.img; \
	$(OOFS_TOOL) check $(BUILD)/oofs-after-marker.img; \
	$(OOFS_TOOL) format $(BUILD)/oofs-remove-before.img 32 \
		0000000000000000000000000000000A; \
	$(OOFS_IMAGE_TEST) prepare-remove-fault $(BUILD)/oofs-remove-before.img; \
	$(OOFS_IMAGE_TEST) interrupt-remove-before $(BUILD)/oofs-remove-before.img; \
	$(OOFS_IMAGE_TEST) verify-remove-old $(BUILD)/oofs-remove-before.img; \
	$(OOFS_TOOL) check $(BUILD)/oofs-remove-before.img; \
	$(OOFS_TOOL) format $(BUILD)/oofs-remove-after.img 32 \
		0000000000000000000000000000000B; \
	$(OOFS_IMAGE_TEST) prepare-remove-fault $(BUILD)/oofs-remove-after.img; \
	$(OOFS_IMAGE_TEST) interrupt-remove-after $(BUILD)/oofs-remove-after.img; \
	$(OOFS_IMAGE_TEST) verify-remove-new $(BUILD)/oofs-remove-after.img; \
	$(OOFS_TOOL) check $(BUILD)/oofs-remove-after.img; \
	$(OOFS_TOOL) format $(BUILD)/oofs-large.img 128 \
		00000000000000000000000000000004; \
	$(OOFS_IMAGE_TEST) large-write $(BUILD)/oofs-large.img; \
	$(OOFS_IMAGE_TEST) large-verify $(BUILD)/oofs-large.img; \
	$(OOFS_TOOL) check $(BUILD)/oofs-large.img; \
	$(OOFS_TOOL) format $(BUILD)/oofs-groups.img 65536 \
		00000000000000000000000000000005; \
	$(OOFS_IMAGE_TEST) group-write $(BUILD)/oofs-groups.img; \
	$(OOFS_IMAGE_TEST) group-verify $(BUILD)/oofs-groups.img; \
	$(OOFS_TOOL) check $(BUILD)/oofs-groups.img; \
	$(OOFS_TOOL) format-eager $(BUILD)/oofs-multi-extent.img 98304 \
		00000000000000000000000000000006; \
	$(OOFS_IMAGE_TEST) multi-write $(BUILD)/oofs-multi-extent.img; \
	$(OOFS_IMAGE_TEST) multi-shrink $(BUILD)/oofs-multi-extent.img; \
	$(OOFS_IMAGE_TEST) multi-verify $(BUILD)/oofs-multi-extent.img; \
	$(OOFS_TOOL) check $(BUILD)/oofs-multi-extent.img; \
	$(OOFS_TOOL) format $(BUILD)/oofs-move.img 128 \
		00000000000000000000000000000008; \
	$(OOFS_IMAGE_TEST) move-write $(BUILD)/oofs-move.img; \
	$(OOFS_IMAGE_TEST) move-verify $(BUILD)/oofs-move.img; \
	$(OOFS_TOOL) check $(BUILD)/oofs-move.img; \
	$(OOFS_TOOL) format-eager $(BUILD)/oofs-bitmap-index.img \
		$$((($(OOFS_BITMAP_INDEX_LEAF_CAPACITY) + 1) * \
		$(OOFS_BITMAP_GROUP_BLOCKS) + 10)) \
		00000000000000000000000000000007; \
	$(OOFS_TOOL) check $(BUILD)/oofs-bitmap-index.img; \
	echo "Host unit tests passed"

$(OOFS_IMAGE_TEST): $(ROOT)/tests/integration/oofs_image_test.cpp \
		$(SHARED_OBJECTS) $(ROOT)/module/include/ooos/oofs_volume.h | $(BUILD)
	@mkdir -p $(dir $@)
	$(HOST_CXX) $(HOST_CXXFLAGS) $< $(SHARED_OBJECTS) -o $@

$(OOFS_TOOL): $(ROOT)/tools/oofs.cpp $(ROOT)/module/oofs_disk_format.cpp \
		$(ROOT)/module/include/ooos/oofs_disk_format.h \
		$(ROOT)/core/serialization.cpp \
		$(ROOT)/core/include/ooos/serialization.h \
		$(ROOT)/core/include/ooos/wire.h
	@mkdir -p $(dir $@)
	$(HOST_CXX) $(HOST_CXXFLAGS) -I$(ROOT)/module/include \
		-I$(ROOT)/core/include $(ROOT)/tools/oofs.cpp \
		$(ROOT)/module/oofs_disk_format.cpp \
		$(ROOT)/core/serialization.cpp -o $@

$(BUILD):
	mkdir -p $@

$(BUILD)/runtime.o: $(ROOT)/core/runtime.cpp $(ROOT)/core/include/core/runtime.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/allocator.o: $(ROOT)/core/allocator.cpp $(ROOT)/core/include/core/allocator.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/serialization.o: $(ROOT)/core/serialization.cpp \
	$(ROOT)/core/include/ooos/serialization.h \
	$(ROOT)/core/include/ooos/wire.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/folder_protocol.o: $(ROOT)/kernel/folder_protocol.cpp \
	$(ROOT)/kernel/include/ooos/folder_protocol.h \
	$(ROOT)/kernel/include/ooos/service.h \
	$(ROOT)/core/include/ooos/wire.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/filesystem_protocol.o: $(ROOT)/module/protocols/filesystem_protocol.cpp \
	$(ROOT)/module/include/ooos/filesystem_protocol.h \
	$(ROOT)/core/include/ooos/wire.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/filesystem_v2_protocol.o: $(ROOT)/module/protocols/filesystem_v2_protocol.cpp \
	$(ROOT)/module/include/ooos/filesystem_v2_protocol.h \
	$(ROOT)/core/include/ooos/wire.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/vfs_file_protocol.o: $(ROOT)/module/protocols/vfs_file_protocol.cpp \
	$(ROOT)/module/include/ooos/vfs_file_protocol.h \
	$(ROOT)/module/include/ooos/filesystem_protocol.h \
	$(ROOT)/core/include/ooos/wire.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/vfs_object_protocol.o: \
	$(ROOT)/module/protocols/vfs_object_protocol.cpp \
	$(ROOT)/module/include/ooos/vfs_object_protocol.h \
	$(ROOT)/core/include/ooos/wire.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/vfs_object_operations.o: \
	$(ROOT)/module/protocols/vfs_object_operations.cpp \
	$(ROOT)/module/include/ooos/vfs_object_operations.h \
	$(ROOT)/module/include/ooos/vfs_object_protocol.h \
	$(ROOT)/core/include/ooos/wire.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/vfs_object_dispatcher.o: \
	$(ROOT)/module/services/vfs_object_dispatcher.cpp \
	$(ROOT)/module/include/ooos/vfs_object_dispatcher.h \
	$(ROOT)/module/include/ooos/vfs_object_protocol.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/block_protocol.o: $(ROOT)/module/protocols/block_protocol.cpp \
	$(ROOT)/module/include/ooos/block_protocol.h \
	$(ROOT)/core/include/ooos/wire.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/keyboard_layout.o: $(ROOT)/module/keyboard_layout.cpp \
		$(ROOT)/module/include/ooos/keyboard_layout.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/keyboard_protocol.o: $(ROOT)/module/keyboard_protocol.cpp \
		$(ROOT)/module/include/ooos/keyboard_protocol.h \
		$(ROOT)/module/include/ooos/keyboard_layout.h \
		$(ROOT)/core/include/ooos/wire.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/virtual_terminal_protocol.o: \
	$(ROOT)/module/protocols/virtual_terminal_protocol.cpp \
	$(ROOT)/module/include/ooos/virtual_terminal_protocol.h \
	$(ROOT)/core/include/ooos/wire.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/oofs_disk_format.o: $(ROOT)/module/oofs_disk_format.cpp \
	$(ROOT)/module/include/ooos/oofs_disk_format.h \
	$(ROOT)/core/include/ooos/wire.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/oofs_readonly.o: $(ROOT)/module/oofs_readonly.cpp \
	$(ROOT)/module/include/ooos/oofs_readonly.h \
	$(ROOT)/module/include/ooos/oofs_disk_format.h \
	$(ROOT)/core/include/ooos/wire.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/oofs_journal.o: $(ROOT)/module/oofs_journal.cpp \
	$(ROOT)/module/include/ooos/oofs_journal.h \
	$(ROOT)/module/include/ooos/oofs_disk_format.h \
	$(ROOT)/core/include/ooos/wire.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/oofs_volume.o: $(ROOT)/module/oofs_volume.cpp \
	$(ROOT)/module/include/ooos/oofs_volume.h \
	$(ROOT)/module/include/ooos/oofs_journal.h \
	$(ROOT)/module/include/ooos/oofs_readonly.h \
	$(ROOT)/core/include/ooos/wire.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/file_protocol.o: $(ROOT)/kernel/file_protocol.cpp \
	$(ROOT)/kernel/include/ooos/file_protocol.h \
	$(ROOT)/kernel/include/ooos/filesystem.h \
	$(ROOT)/core/include/ooos/wire.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/object.o: $(ROOT)/core/object.cpp \
	$(ROOT)/core/include/ooos/object.h \
	$(ROOT)/core/include/ooos/permissions.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/permissions.o: $(ROOT)/core/permissions.cpp \
	$(ROOT)/core/include/ooos/permissions.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/user_database.o: $(ROOT)/core/user_database.cpp \
	$(ROOT)/core/include/ooos/user_database.h \
	$(ROOT)/core/include/ooos/permissions.h \
	$(ROOT)/core/include/ooos/serialization.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/message.o: $(ROOT)/kernel/message.cpp \
	$(ROOT)/kernel/include/ooos/message.h \
	$(ROOT)/core/include/ooos/object.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/handle.o: $(ROOT)/kernel/handle.cpp \
	$(ROOT)/kernel/include/ooos/handle.h \
	$(ROOT)/kernel/include/ooos/message.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/native_messages.o: $(ROOT)/kernel/native_messages.cpp \
	$(ROOT)/kernel/include/ooos/native_messages.h \
	$(ROOT)/kernel/include/ooos/handle.h \
	$(ROOT)/kernel/include/ooos/message.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/process.o: $(ROOT)/kernel/process.cpp \
	$(ROOT)/kernel/include/ooos/process.h \
	$(ROOT)/core/include/ooos/permissions.h \
	$(ROOT)/core/include/ooos/object.h \
	$(ROOT)/kernel/include/ooos/memory.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/sleep_queue.o: $(ROOT)/kernel/sleep_queue.cpp \
	$(ROOT)/kernel/include/ooos/sleep_queue.h \
	$(ROOT)/kernel/include/ooos/process.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/process_launch.o: $(ROOT)/kernel/process_launch.cpp \
	$(ROOT)/kernel/include/ooos/process_launch.h \
	$(ROOT)/kernel/include/ooos/process.h $(ROOT)/kernel/include/ooos/handle.h \
	$(ROOT)/core/include/ooos/wire.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/syscall_handler.o: $(ROOT)/kernel/syscall_handler.cpp \
	$(ROOT)/kernel/include/ooos/syscall_handler.h \
	$(ROOT)/module/include/ooos/process_create_protocol.h \
	$(ROOT)/kernel/include/ooos/native_messages.h \
	$(ROOT)/kernel/include/ooos/handle.h $(ROOT)/kernel/include/ooos/message.h \
	$(ROOT)/kernel/include/ooos/process.h $(ROOT)/kernel/include/ooos/syscall.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/process_create_protocol.o: \
	$(ROOT)/module/protocols/process_create_protocol.cpp \
	$(ROOT)/module/include/ooos/process_create_protocol.h \
	$(ROOT)/core/include/ooos/wire.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/process_stubs.o: $(ROOT)/tests/unit/support/process_stubs.cpp \
	$(ROOT)/kernel/include/ooos/memory.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/kernel_event_dispatcher.o: $(ROOT)/kernel/kernel_event_dispatcher.cpp \
	$(ROOT)/kernel/include/ooos/kernel_event_dispatcher.h \
	$(ROOT)/core/include/ooos/kernel_event_protocol.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/service.o: $(ROOT)/kernel/service.cpp \
	$(ROOT)/kernel/include/ooos/service.h \
	$(ROOT)/kernel/include/ooos/message.h \
	$(ROOT)/core/include/ooos/object.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/discovery_protocol.o: $(ROOT)/kernel/discovery_protocol.cpp \
	$(ROOT)/kernel/include/ooos/discovery_protocol.h \
	$(ROOT)/kernel/include/ooos/service.h \
	$(ROOT)/core/include/ooos/wire.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/discovery_service.o: $(ROOT)/kernel/discovery_service.cpp \
	$(ROOT)/kernel/include/ooos/discovery_service.h \
	$(ROOT)/kernel/include/ooos/discovery_protocol.h \
	$(ROOT)/kernel/include/ooos/service.h \
	$(ROOT)/kernel/include/ooos/message.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/service_process.o: $(ROOT)/kernel/service_process.cpp \
	$(ROOT)/kernel/include/ooos/service_process.h \
	$(ROOT)/kernel/include/ooos/service.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/vfs_namespace.o: $(ROOT)/module/services/vfs_namespace.cpp \
	$(ROOT)/module/include/ooos/vfs_namespace.h \
	$(ROOT)/kernel/include/ooos/service.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/mount_table.o: $(ROOT)/module/services/mount_table.cpp \
	$(ROOT)/module/include/ooos/mount_table.h \
	$(ROOT)/module/include/ooos/vfs_namespace.h \
	$(ROOT)/kernel/include/ooos/service.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/filesystem.o: $(ROOT)/kernel/filesystem.cpp \
	$(ROOT)/kernel/include/ooos/filesystem.h \
	$(ROOT)/kernel/include/ooos/filesystem_driver.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/erofs_image.o: $(ROOT)/core/erofs_image.cpp \
	$(ROOT)/core/include/ooos/erofs.h \
	$(ROOT)/core/include/ooos/wire.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/elf_loader.o: $(ROOT)/kernel/elf_loader.cpp \
	$(ROOT)/kernel/include/ooos/elf_loader.h \
	$(ROOT)/kernel/include/ooos/module_abi.h \
	$(ROOT)/core/include/ooos/wire.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/module_memory_target.o: $(ROOT)/kernel/module_memory_target.cpp \
	$(ROOT)/kernel/include/ooos/module_memory_target.h \
	$(ROOT)/kernel/include/ooos/elf_loader.h \
	$(ROOT)/kernel/include/ooos/memory.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/iommu.o: $(ROOT)/kernel/iommu.cpp \
	$(ROOT)/kernel/include/ooos/iommu.h \
	$(ROOT)/core/include/ooos/wire.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/pci.o: $(ROOT)/kernel/pci.cpp \
	$(ROOT)/kernel/include/ooos/pci.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/virtio_queue.o: $(ROOT)/kernel/virtio_queue.cpp \
	$(ROOT)/kernel/include/ooos/virtio_queue.h \
	$(ROOT)/core/include/ooos/object.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/erofs_file_system.o: $(ROOT)/kernel/erofs/erofs_file_system.cpp \
	$(ROOT)/kernel/include/ooos/erofs_file_system.h \
	$(ROOT)/core/include/ooos/erofs.h \
	$(ROOT)/kernel/include/ooos/filesystem_driver.h \
	$(ROOT)/module/include/ooos/vfs_namespace.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/vfs.o: $(ROOT)/kernel/vfs.cpp $(ROOT)/kernel/include/ooos/vfs.h \
	$(ROOT)/core/include/ooos/erofs.h \
	$(ROOT)/kernel/include/ooos/erofs_file_system.h \
	$(ROOT)/kernel/include/ooos/filesystem_driver.h \
	$(ROOT)/module/include/ooos/mount_table.h \
	$(ROOT)/module/include/ooos/vfs_namespace.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/folder_service.o: $(ROOT)/kernel/folder_service.cpp \
	$(ROOT)/kernel/include/ooos/folder_service.h \
	$(ROOT)/kernel/include/ooos/folder_protocol.h \
	$(ROOT)/kernel/include/ooos/vfs.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/file_service.o: $(ROOT)/kernel/file_service.cpp \
	$(ROOT)/kernel/include/ooos/file_service.h \
	$(ROOT)/kernel/include/ooos/file_protocol.h \
	$(ROOT)/kernel/include/ooos/vfs.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/service_manager.o: $(ROOT)/kernel/service_manager.cpp \
	$(ROOT)/kernel/include/ooos/service_manager.h \
	$(ROOT)/kernel/include/ooos/service.h \
	$(ROOT)/kernel/include/ooos/service_process.h \
	$(ROOT)/kernel/include/ooos/vfs.h \
	$(ROOT)/module/include/ooos/mount_table.h \
	$(ROOT)/kernel/include/ooos/process.h \
	$(ROOT)/kernel/include/ooos/folder_service.h \
	$(ROOT)/kernel/include/ooos/file_service.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/protocol/boot_image_protocol_test: \
	$(ROOT)/module/include/ooos/boot_image_protocol.h

$(BUILD)/userspace/libc_test: \
	$(ROOT)/tests/unit/userspace/libc_test.cpp \
	$(BUILD)/userspace/stdlib_test.o $(BUILD)/allocator.o \
	$(ROOT)/tests/unit/test_harness.h | $(BUILD)
	@mkdir -p $(dir $@)
	$(HOST_CXX) $(HOST_CXXFLAGS) $< \
		$(BUILD)/userspace/stdlib_test.o \
		$(BUILD)/allocator.o -o $@

$(BUILD)/userspace/stdio_test: \
	$(ROOT)/tests/unit/userspace/stdio_test.cpp \
	$(ROOT)/userspace/libc/file_stream.cpp \
	$(ROOT)/userspace/libc/stdio.cpp \
	$(ROOT)/userspace/include/stdio.h \
	$(ROOT)/userspace/include/errno.h \
	$(ROOT)/userspace/include/fcntl.h \
	$(ROOT)/userspace/include/unistd.h \
	$(ROOT)/userspace/include/string.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -I$(ROOT)/userspace/include \
		$(ROOT)/tests/unit/userspace/stdio_test.cpp \
		$(ROOT)/userspace/libc/file_stream.cpp \
		$(ROOT)/userspace/libc/stdio.cpp -o $@

$(BUILD)/userspace/startup_test: \
	$(ROOT)/tests/unit/userspace/startup_test.cpp \
	$(BUILD)/userspace/startup_test.o $(ROOT)/tests/unit/test_harness.h | $(BUILD)
	@mkdir -p $(dir $@)
	$(HOST_CXX) $(HOST_CXXFLAGS) -idirafter $(ROOT)/userspace/include $< \
		$(BUILD)/userspace/startup_test.o -o $@

$(BUILD)/userspace/startup_test.o: $(ROOT)/userspace/libc/startup.cpp \
	$(ROOT)/userspace/include/ooos/user_startup.h | $(BUILD)
	@mkdir -p $(dir $@)
	$(HOST_CXX) $(HOST_CXXFLAGS) -I$(ROOT)/userspace/include -c $< -o $@

$(BUILD)/userspace/stdlib_test.o: $(ROOT)/userspace/libc/stdlib.cpp \
	$(ROOT)/userspace/include/stdlib.h \
	$(ROOT)/userspace/include/stdio.h \
	$(ROOT)/userspace/include/errno.h \
	$(ROOT)/core/include/core/allocator.h \
	$(ROOT)/userspace/include/ooos/user_syscall.h | $(BUILD)
	@mkdir -p $(dir $@)
	$(HOST_CXX) $(HOST_CXXFLAGS) -I$(ROOT)/userspace/include \
		-DOOOS_USERSPACE_HOST_TEST \
		-Dmalloc=ooos_test_malloc -Dcalloc=ooos_test_calloc \
		-Drealloc=ooos_test_realloc -Dfree=ooos_test_free \
		-Dexit=ooos_test_exit -D_Exit=ooos_test__Exit \
		-Dabort=ooos_test_abort -Dstrtol=ooos_test_strtol \
		-Dstrtoul=ooos_test_strtoul -Datoi=ooos_test_atoi \
		-Dabs=ooos_test_abs -Dlabs=ooos_test_labs -c $< -o $@

# Each test source under tests/unit/<dir>/<name>_test.cpp links the shared
# objects.
$(BUILD)/%: $(ROOT)/tests/unit/%.cpp $(SHARED_OBJECTS) $(ROOT)/tests/unit/test_harness.h | $(BUILD)
	@mkdir -p $(dir $@)
	$(HOST_CXX) $(HOST_CXXFLAGS) $< $(SHARED_OBJECTS) -o $@

$(BUILD)/userspace/oosh_syntax_test: $(ROOT)/tests/unit/userspace/oosh_syntax_test.cpp \
		$(ROOT)/userspace/oosh/syntax.cpp $(ROOT)/userspace/oosh/runtime.cpp \
		$(ROOT)/userspace/include/ooos/oosh_syntax.h $(ROOT)/userspace/include/ooos/oosh_runtime.h \
		$(ROOT)/tests/unit/test_harness.h | $(BUILD)
	@mkdir -p $(dir $@)
	$(HOST_CXX) $(HOST_CXXFLAGS) -idirafter $(ROOT)/userspace/include $< \
		$(ROOT)/userspace/oosh/syntax.cpp $(ROOT)/userspace/oosh/runtime.cpp -o $@

clean:
	rm -rf $(BUILD)
