.PHONY: all kernel modules tools iso check demo demo-check keyboard-input-check test run clean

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

demo:
	$(MAKE) -C kernel demo

demo-check:
	$(MAKE) -C kernel demo-check

keyboard-input-check:
	$(MAKE) -C kernel keyboard-input-check

test:
	$(MAKE) -C tests test

run:
	$(MAKE) -C kernel run

clean:
	$(MAKE) -C kernel clean
	$(MAKE) -C module clean
	$(MAKE) -C tests clean
	$(MAKE) -C tools clean
