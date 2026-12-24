# OOOS Code Quality Notes

This file tracks concrete readability and maintenance work. It complements
`GUIDELINES.md`; it does not define new architecture or development policy.

## Current review

- `kernel/elf_loader.cpp` now separates segment validation from image parsing.
  It reports malformed input, unsupported permissions, address-range errors,
  and target failures distinctly.
- Loader and protocol inputs remain explicitly bounded. Kernel code stays
  freestanding and does not rely on exceptions, RTTI, or hidden allocation.
- ELF writable-executable segments are rejected, but page tables do not yet
  enforce NX. EFER.NXE and per-page execute permissions are a long-term goal;
  this limitation is documented in `docs/protocols/module_abi.md`.
- `kernel/kernel.cpp` is still large and mixes boot wiring, hardware adapters,
  process switching, and smoke programs. Splitting it should follow subsystem
  boundaries and preserve the existing testable interfaces.
- `kernel/Makefile` and `tests/Makefile` repeat source dependency rules. Keep
  them explicit while their target sets differ; consider shared build
  fragments only if duplication starts causing stale or inconsistent builds.
- Older core/process increments in `.agents/PLAN.md` have been summarized;
  recent EROFS/module increments retain their completion evidence and limits.
- `ModuleMemoryTarget` now isolates page operations behind callbacks and has
  host coverage. It is not wired to process startup yet; keep the loader,
  process lifecycle, and EROFS byte source as separate testable boundaries.

## Completed quality increments

- 2026-12-24: clarified ELF segment validation and error statuses; rejected
  zero alignment, which the documented module ABI does not permit.
- 2026-12-24: added a transactional page target with BSS clearing, bounded
  mapped memory, and rollback tests.
