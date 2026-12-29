#include "ooos/cpu.h"

#include <stdint.h>

#include "ooos/process.h"
#include "ooos/serial.h"

namespace ooos {
extern ProcessId g_current_process;
}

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
extern "C" void isr_stub_0();
extern "C" void isr_stub_1();
extern "C" void isr_stub_2();
extern "C" void isr_stub_3();
extern "C" void isr_stub_4();
extern "C" void isr_stub_5();
extern "C" void isr_stub_6();
extern "C" void isr_stub_7();
extern "C" void isr_stub_8();
extern "C" void isr_stub_9();
extern "C" void isr_stub_10();
extern "C" void isr_stub_11();
extern "C" void isr_stub_12();
extern "C" void isr_stub_13();
extern "C" void isr_stub_14();
extern "C" void isr_stub_15();
extern "C" void isr_stub_16();
extern "C" void isr_stub_17();
extern "C" void isr_stub_18();
extern "C" void isr_stub_19();
extern "C" void isr_stub_20();
extern "C" void isr_stub_21();
extern "C" void isr_stub_22();
extern "C" void isr_stub_23();
extern "C" void isr_stub_24();
extern "C" void isr_stub_25();
extern "C" void isr_stub_26();
extern "C" void isr_stub_27();
extern "C" void isr_stub_28();
extern "C" void isr_stub_29();
extern "C" void isr_stub_30();
extern "C" void isr_stub_31();
extern "C" void isr_stub_default();
extern "C" void user_syscall_stub();
extern "C" void timer_interrupt_stub();
extern "C" void irq1_interrupt_stub();
extern "C" void KeyboardInterruptDispatch();
extern "C" char stack_top[];

void WriteSerialHex64(uint64_t value) {
  static constexpr char kHex[] = "0123456789abcdef";
  char buffer[19] = "0x0000000000000000";
  for (uint32_t index = 0; index < 16; ++index) {
    buffer[2 + index] = kHex[(value >> (60 - index * 4)) & 0xF];
  }
  WriteSerialLine(buffer);
}

const char* ExceptionName(uint64_t vector) {
  switch (vector) {
    case 0: return "divide error";
    case 1: return "debug";
    case 3: return "breakpoint";
    case 6: return "invalid opcode";
    case 8: return "double fault";
    case 13: return "general protection fault";
    case 14: return "page fault";
    default: return "exception";
  }
}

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

void SetIdtEntry(uint16_t index, uint64_t handler, uint8_t attributes) {
  idt[index] = IdtEntry{static_cast<uint16_t>(handler), 0x10, 0, attributes,
                        static_cast<uint16_t>(handler >> 16),
                        static_cast<uint32_t>(handler >> 32), 0};
}

void InstallIdt() {
  const uint64_t default_handler = reinterpret_cast<uint64_t>(isr_stub_default);
  for (uint16_t index = 0; index < 256; ++index) {
    SetIdtEntry(index, default_handler, 0x8E);
  }
  const uint64_t exception_handlers[32] = {
      reinterpret_cast<uint64_t>(isr_stub_0),  reinterpret_cast<uint64_t>(isr_stub_1),
      reinterpret_cast<uint64_t>(isr_stub_2),  reinterpret_cast<uint64_t>(isr_stub_3),
      reinterpret_cast<uint64_t>(isr_stub_4),  reinterpret_cast<uint64_t>(isr_stub_5),
      reinterpret_cast<uint64_t>(isr_stub_6),  reinterpret_cast<uint64_t>(isr_stub_7),
      reinterpret_cast<uint64_t>(isr_stub_8),  reinterpret_cast<uint64_t>(isr_stub_9),
      reinterpret_cast<uint64_t>(isr_stub_10), reinterpret_cast<uint64_t>(isr_stub_11),
      reinterpret_cast<uint64_t>(isr_stub_12), reinterpret_cast<uint64_t>(isr_stub_13),
      reinterpret_cast<uint64_t>(isr_stub_14), reinterpret_cast<uint64_t>(isr_stub_15),
      reinterpret_cast<uint64_t>(isr_stub_16), reinterpret_cast<uint64_t>(isr_stub_17),
      reinterpret_cast<uint64_t>(isr_stub_18), reinterpret_cast<uint64_t>(isr_stub_19),
      reinterpret_cast<uint64_t>(isr_stub_20), reinterpret_cast<uint64_t>(isr_stub_21),
      reinterpret_cast<uint64_t>(isr_stub_22), reinterpret_cast<uint64_t>(isr_stub_23),
      reinterpret_cast<uint64_t>(isr_stub_24), reinterpret_cast<uint64_t>(isr_stub_25),
      reinterpret_cast<uint64_t>(isr_stub_26), reinterpret_cast<uint64_t>(isr_stub_27),
      reinterpret_cast<uint64_t>(isr_stub_28), reinterpret_cast<uint64_t>(isr_stub_29),
      reinterpret_cast<uint64_t>(isr_stub_30), reinterpret_cast<uint64_t>(isr_stub_31)};
  for (uint16_t index = 0; index < 32; ++index) {
    const uint8_t attributes = index == 3 ? 0xEE : 0x8E;
    SetIdtEntry(index, exception_handlers[index], attributes);
  }
  SetIdtEntry(0x20, reinterpret_cast<uint64_t>(timer_interrupt_stub), 0x8E);
  SetIdtEntry(0x21, reinterpret_cast<uint64_t>(irq1_interrupt_stub), 0x8E);
  SetIdtEntry(0x80, reinterpret_cast<uint64_t>(user_syscall_stub), 0xEE);
  const IdtPointer pointer{sizeof(idt) - 1,
                           reinterpret_cast<uint64_t>(&idt[0])};
  __asm__ volatile("lidt %0" : : "m"(pointer));
  uint16_t task_selector = 0x30;
  __asm__ volatile("ltr %0" : : "r"(task_selector));
}

}  // namespace

extern "C" void InterruptDispatch(InterruptFrame* frame) {
  if (frame == nullptr) {
    WriteSerialLine("OOOS: fatal interrupt or exception");
    WriteSerialLine("OOOS: missing interrupt frame");
    for (;;) __asm__ volatile("cli; hlt");
  }

  if (frame->vector == 0x21) {
    __asm__ volatile("outb %0, %1" : : "a"(static_cast<uint8_t>(0x20)),
                     "Nd"(static_cast<uint16_t>(0x20)));
    KeyboardInterruptDispatch();
    return;
  }

  const bool from_user = (frame->cs & 3) == 3;
  if (frame->vector == 14) {
    uint64_t cr2 = 0;
    __asm__ volatile("mov %%cr2, %0" : "=r"(cr2));
    WriteSerialLine(from_user ? "OOOS: user page fault"
                              : "OOOS: kernel page fault");
    WriteSerial("OOOS: page fault vector=");
    WriteSerialHex64(frame->vector);
    WriteSerial("OOOS: page fault error=");
    WriteSerialHex64(frame->error_code);
    WriteSerial("OOOS: page fault cr2=");
    WriteSerialHex64(cr2);
    WriteSerial("OOOS: page fault rip=");
    WriteSerialHex64(frame->rip);
    WriteSerial("OOOS: page fault process=");
    WriteSerialHex64(g_current_process);
  } else {
    WriteSerialLine(from_user ? "OOOS: user exception"
                              : "OOOS: fatal kernel exception");
    WriteSerial("OOOS: exception name=");
    WriteSerialLine(ExceptionName(frame->vector));
    WriteSerial("OOOS: exception vector=");
    WriteSerialHex64(frame->vector);
    WriteSerial("OOOS: exception error=");
    WriteSerialHex64(frame->error_code);
    WriteSerial("OOOS: exception rip=");
    WriteSerialHex64(frame->rip);
    WriteSerial("OOOS: exception process=");
    WriteSerialHex64(g_current_process);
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
