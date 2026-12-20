#include "ooos/cpu.h"

#include <stdint.h>

#include "ooos/serial.h"

namespace ooos {
namespace {

struct [[gnu::packed]] GdtPointer { uint16_t limit; uint64_t base; };
struct [[gnu::packed]] IdtEntry {
  uint16_t offset_low;
  uint16_t selector;
  uint8_t ist;
  uint8_t type_attributes;
  uint16_t offset_middle;
  uint32_t offset_high;
  uint32_t reserved;
};
struct [[gnu::packed]] IdtPointer { uint16_t limit; uint64_t base; };
struct [[gnu::packed]] TaskStateSegment {
  uint32_t reserved0;
  uint64_t rsp0;
  uint64_t rsp1;
  uint64_t rsp2;
  uint64_t reserved1;
  uint64_t ist[7];
  uint64_t reserved2;
  uint16_t reserved3;
  uint16_t io_map_base;
};

alignas(8) uint64_t gdt[8];
alignas(16) IdtEntry idt[256];
alignas(16) TaskStateSegment tss;
extern "C" void default_interrupt_stub();
extern "C" void user_syscall_stub();
extern "C" void timer_interrupt_stub();
extern "C" char stack_top[];

void InstallGdt() {
  gdt[0] = 0;
  gdt[1] = 0x00CF9A000000FFFFULL;  // 32-bit bootstrap code.
  gdt[2] = 0x00AF9A000000FFFFULL;  // 64-bit kernel code.
  gdt[3] = 0x00AF92000000FFFFULL;  // 64-bit kernel data.
  gdt[4] = 0x00AFFA000000FFFFULL;  // 64-bit user code, DPL 3.
  gdt[5] = 0x00AFF2000000FFFFULL;  // 64-bit user data, DPL 3.
  tss = TaskStateSegment{};
  tss.rsp0 = reinterpret_cast<uint64_t>(stack_top);
  tss.io_map_base = sizeof(TaskStateSegment);
  const uint64_t tss_base = reinterpret_cast<uint64_t>(&tss);
  const uint64_t tss_limit = sizeof(TaskStateSegment) - 1;
  gdt[6] = (tss_limit & 0xFFFFULL) |
           ((tss_base & 0xFFFFFFULL) << 16) |
           (0x89ULL << 40) |
           (((tss_limit >> 16) & 0xFULL) << 48) |
           (((tss_base >> 24) & 0xFFULL) << 56);
  gdt[7] = tss_base >> 32;
  const GdtPointer pointer{sizeof(gdt) - 1,
                           reinterpret_cast<uint64_t>(&gdt[0])};
  __asm__ volatile("lgdt %0" : : "m"(pointer));
  uint16_t data_selector = 0x18;
  __asm__ volatile("mov %0, %%ds\nmov %0, %%es\nmov %0, %%ss\n"
                   : : "r"(data_selector));
}

void InstallIdt() {
  const uint64_t handler = reinterpret_cast<uint64_t>(default_interrupt_stub);
  const uint64_t syscall_handler = reinterpret_cast<uint64_t>(user_syscall_stub);
  for (uint16_t index = 0; index < 256; ++index) {
    const uint64_t entry = index == 0x80
                               ? syscall_handler
                               : (index == 0x20
                                      ? reinterpret_cast<uint64_t>(timer_interrupt_stub)
                                      : handler);
    const uint8_t attributes = index == 3 || index == 0x80 ? 0xEE : 0x8E;
    idt[index] = IdtEntry{static_cast<uint16_t>(entry), 0x10, 0, attributes,
                          static_cast<uint16_t>(entry >> 16),
                          static_cast<uint32_t>(entry >> 32), 0};
  }
  const IdtPointer pointer{sizeof(idt) - 1,
                           reinterpret_cast<uint64_t>(&idt[0])};
  __asm__ volatile("lidt %0" : : "m"(pointer));
  uint16_t task_selector = 0x30;
  __asm__ volatile("ltr %0" : : "r"(task_selector));
}

}  // namespace

extern "C" [[noreturn]] void InterruptDispatch(uint64_t* frame) {
  if (frame != nullptr && (frame[1] & 3) == 3) {
    WriteSerialLine("OOOS: user process entered the kernel via exception");
  } else {
    WriteSerialLine("OOOS: fatal interrupt or exception");
  }
  WriteSerialLine("OOOS: CPU halted");
  for (;;) __asm__ volatile("cli; hlt");
}

void ActivateAddressSpace(uint64_t address_space_root) {
  __asm__ volatile("mov %0, %%cr3" : : "r"(address_space_root) : "memory");
}

void InitializeCpuTables() {
  InstallGdt();
  InstallIdt();
  WriteSerialLine("OOOS: GDT and IDT installed");
}

}  // namespace ooos
