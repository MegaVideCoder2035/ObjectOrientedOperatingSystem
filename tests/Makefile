ROOT := $(abspath ..)
BUILD := $(ROOT)/build/tests
HOST_CXX ?= clang++
HOST_CXXFLAGS ?= -std=c++20 -Wall -Wextra -Werror -O2 -fno-builtin \
	-I$(ROOT)/core/include -I$(ROOT)/kernel/include -I$(ROOT)/tests/unit

SHARED_OBJECTS := $(BUILD)/runtime.o $(BUILD)/allocator.o \
	$(BUILD)/serialization.o $(BUILD)/folder_protocol.o \
	$(BUILD)/file_protocol.o

TEST_SOURCES := $(wildcard $(ROOT)/tests/unit/core/*_test.cpp) \
	$(wildcard $(ROOT)/tests/unit/serialization/*_test.cpp) \
	$(wildcard $(ROOT)/tests/unit/protocol/*_test.cpp)
TEST_BINARIES := $(patsubst $(ROOT)/tests/unit/%.cpp,$(BUILD)/%,$(TEST_SOURCES))

.PHONY: test clean

test: $(TEST_BINARIES)
	@set -e; for binary in $(TEST_BINARIES); do \
		echo "RUN $$binary"; \
		"$$binary"; \
	done; \
	echo "Host unit tests passed"

$(BUILD):
	mkdir -p $@

$(BUILD)/runtime.o: $(ROOT)/core/runtime.cpp $(ROOT)/core/include/core/runtime.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/allocator.o: $(ROOT)/core/allocator.cpp $(ROOT)/core/include/core/allocator.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/serialization.o: $(ROOT)/kernel/serialization.cpp \
	$(ROOT)/kernel/include/ooos/serialization.h \
	$(ROOT)/kernel/include/ooos/wire.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/folder_protocol.o: $(ROOT)/kernel/folder_protocol.cpp \
	$(ROOT)/kernel/include/ooos/folder_protocol.h \
	$(ROOT)/kernel/include/ooos/service.h \
	$(ROOT)/kernel/include/ooos/wire.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

$(BUILD)/file_protocol.o: $(ROOT)/kernel/file_protocol.cpp \
	$(ROOT)/kernel/include/ooos/file_protocol.h \
	$(ROOT)/kernel/include/ooos/filesystem.h \
	$(ROOT)/kernel/include/ooos/wire.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -c $< -o $@

# Each test source under tests/unit/<dir>/<name>_test.cpp links the shared
# objects.
$(BUILD)/%: $(ROOT)/tests/unit/%.cpp $(SHARED_OBJECTS) $(ROOT)/tests/unit/test_harness.h | $(BUILD)
	@mkdir -p $(dir $@)
	$(HOST_CXX) $(HOST_CXXFLAGS) $< $(SHARED_OBJECTS) -o $@

clean:
	rm -rf $(BUILD)
