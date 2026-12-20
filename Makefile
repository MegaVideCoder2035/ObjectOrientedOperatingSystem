.PHONY: all kernel iso check run clean

all: iso

kernel:
	$(MAKE) -C kernel all

iso:
	$(MAKE) -C kernel iso

check:
	$(MAKE) -C kernel check

run:
	$(MAKE) -C kernel run

clean:
	$(MAKE) -C kernel clean
