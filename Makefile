.PHONY: all kernel modules tools iso check test run clean

all: iso

kernel:
	$(MAKE) -C kernel all

modules:
	$(MAKE) -C module all

tools:
	$(MAKE) -C tools all

iso:
	$(MAKE) -C kernel iso

check:
	$(MAKE) -C kernel check

test:
	$(MAKE) -C tests test

run:
	$(MAKE) -C kernel run

clean:
	$(MAKE) -C kernel clean
	$(MAKE) -C module clean
	$(MAKE) -C tests clean
	$(MAKE) -C tools clean
