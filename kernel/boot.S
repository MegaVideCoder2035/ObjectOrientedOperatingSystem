.section .multiboot, "a"
.align 4
.long 0x1BADB002
.long 0
.long -(0x1BADB002)

.section .text
.code32
.global _start
.global default_interrupt_stub
.type _start, @function
.extern kmain
.extern InterruptDispatch

_start:
    cli
    # Preserve Multiboot hand-off before BSS clear and page-table setup.
    movl %eax, %esi
    movl %ebx, %edi

    # Zero BSS before using the stack or global C++ objects.
    movl $__bss_start, %eax
    movl $__bss_end, %ecx
    cld
.clear_bss:
    cmpl %ecx, %eax
    jae .bss_done
    movb $0, (%eax)
    incl %eax
    jmp .clear_bss
.bss_done:
    movl $stack_top, %esp
    movl %esp, %ebp
    movl %esi, multiboot_magic
    movl %edi, multiboot_info

    # Build identity-mapped 2 MiB pages covering the first 1 GiB.
    movl $kernel_pml4, %eax
    movl $pdpt, %ebx
    movl %ebx, (%eax)
    orl $0x3, (%eax)

    movl $pdpt, %eax
    movl $page_directory, %ebx
    movl %ebx, (%eax)
    orl $0x3, (%eax)

    movl $page_directory, %edi
    xorl %ecx, %ecx
.map_pages:
    movl %ecx, %eax
    shll $21, %eax
    orl $0x83, %eax
    movl %eax, (%edi)
    movl $0, 4(%edi)
    addl $8, %edi
    incl %ecx
    cmpl $512, %ecx
    jne .map_pages

    # Enable PAE, long mode, and paging, then enter the 64-bit code segment.
    movl %cr4, %eax
    orl $0x20, %eax
    movl %eax, %cr4
    movl $kernel_pml4, %eax
    movl %eax, %cr3
    movl $0xC0000080, %ecx
    rdmsr
    orl $0x100, %eax
    wrmsr
    movl %cr0, %eax
    orl $0x80000001, %eax
    movl %eax, %cr0
    lgdt gdt_descriptor
    ljmp $0x10, $long_mode

.code64
long_mode:
    movw $0, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %ss
    lea stack_top(%rip), %rsp
    xorq %rbp, %rbp
    # Multiboot passes the magic in EAX and the info pointer in EBX. The
    # 64-bit System V ABI passes the first two arguments in RDI and RSI.
    movl multiboot_magic(%rip), %edi
    movl multiboot_info(%rip), %esi
    call kmain
.halt:
    cli
    hlt
    jmp .halt

default_interrupt_stub:
    cld
    movq %rsp, %rdi
    call InterruptDispatch
    jmp .halt

.global user_syscall_stub
.extern SyscallDispatch
user_syscall_stub:
    cld
    pushq %rax
    pushq %rcx
    pushq %rdx
    pushq %rbx
    pushq %rbp
    pushq %rsi
    pushq %rdi
    pushq %r8
    pushq %r9
    pushq %r10
    pushq %r11
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    movq %rsp, %rdi
    leaq 120(%rsp), %rsi
    call SyscallDispatch
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %r11
    popq %r10
    popq %r9
    popq %r8
    popq %rdi
    popq %rsi
    popq %rbp
    popq %rbx
    popq %rdx
    popq %rcx
    popq %rax
    iretq

.global timer_interrupt_stub
.extern TimerInterrupt
timer_interrupt_stub:
    cld
    pushq %rax
    pushq %rcx
    pushq %rdx
    pushq %rbx
    pushq %rbp
    pushq %rsi
    pushq %rdi
    pushq %r8
    pushq %r9
    pushq %r10
    pushq %r11
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    movq %rsp, %rdi
    addq $120, %rdi
    call TimerInterrupt
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %r11
    popq %r10
    popq %r9
    popq %r8
    popq %rdi
    popq %rsi
    popq %rbp
    popq %rbx
    popq %rdx
    popq %rcx
    popq %rax
    iretq

.global EnterUserMode
EnterUserMode:
    movq %rdi, %cr3
    movw $0x2B, %ax
    movw %ax, %ds
    movw %ax, %es
    pushq $0x2B
    pushq %rdx
    pushfq
    orq $0x200, (%rsp)
    pushq $0x23
    pushq %rsi
    iretq

.section .rodata
.align 8
gdt:
    .quad 0
    .quad 0x00CF9A000000FFFF       # 32-bit code
    .quad 0x00AF9A000000FFFF       # 64-bit code
gdt_descriptor:
    .word . - gdt - 1
    .long gdt

.section .bss
.global kernel_pml4
.align 4096
multiboot_magic:
    .long 0
multiboot_info:
    .long 0
.align 4096
kernel_pml4:
    .skip 4096
pdpt:
    .skip 4096
page_directory:
    .skip 4096
.align 16
stack_bottom:
    .skip 65536
.global stack_top
stack_top:
