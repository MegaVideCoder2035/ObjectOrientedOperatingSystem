ROOT := $(abspath ..)
BUILD := $(ROOT)/build/tools
HOST_CXX ?= clang++
HOST_CXXFLAGS ?= -std=c++20 -Wall -Wextra -Werror -O2

.PHONY: all clean

all: $(BUILD)/oofs $(BUILD)/mkpermissions $(BUILD)/mkusers

$(BUILD):
	mkdir -p $@

$(BUILD)/oofs: $(ROOT)/tools/oofs.cpp \
	$(ROOT)/module/oofs_disk_format.cpp \
	$(ROOT)/module/include/ooos/oofs_disk_format.h \
	$(ROOT)/core/serialization.cpp \
	$(ROOT)/core/include/ooos/serialization.h \
	$(ROOT)/core/include/ooos/wire.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) \
		-I$(ROOT)/module/include -I$(ROOT)/core/include \
		$(ROOT)/tools/oofs.cpp $(ROOT)/module/oofs_disk_format.cpp \
		$(ROOT)/core/serialization.cpp -o $@

$(BUILD)/mkpermissions: $(ROOT)/tools/mkpermissions.cpp \
	$(ROOT)/core/serialization.cpp $(ROOT)/core/runtime.cpp \
	$(ROOT)/core/include/ooos/serialization.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -I$(ROOT)/core/include \
		$(ROOT)/tools/mkpermissions.cpp $(ROOT)/core/serialization.cpp \
		$(ROOT)/core/runtime.cpp -o $@

$(BUILD)/mkusers: $(ROOT)/tools/mkusers.cpp \
	$(ROOT)/core/serialization.cpp $(ROOT)/core/runtime.cpp \
	$(ROOT)/core/include/ooos/serialization.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) -I$(ROOT)/core/include \
		$(ROOT)/tools/mkusers.cpp $(ROOT)/core/serialization.cpp \
		$(ROOT)/core/runtime.cpp -o $@

clean:
	rm -rf $(BUILD)
