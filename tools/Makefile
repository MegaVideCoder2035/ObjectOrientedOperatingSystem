ROOT := $(abspath ..)
BUILD := $(ROOT)/build/tools
HOST_CXX ?= clang++
HOST_CXXFLAGS ?= -std=c++20 -Wall -Wextra -Werror -O2

.PHONY: all clean

all: $(BUILD)/oofs

$(BUILD):
	mkdir -p $@

$(BUILD)/oofs: $(ROOT)/tools/oofs.cpp \
	$(ROOT)/module/oofs_disk_format.cpp \
	$(ROOT)/module/include/ooos/oofs_disk_format.h \
	$(ROOT)/core/include/ooos/wire.h | $(BUILD)
	$(HOST_CXX) $(HOST_CXXFLAGS) \
		-I$(ROOT)/module/include -I$(ROOT)/core/include \
		$(ROOT)/tools/oofs.cpp $(ROOT)/module/oofs_disk_format.cpp -o $@

clean:
	rm -rf $(BUILD)
