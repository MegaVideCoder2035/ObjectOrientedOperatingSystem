.section .multiboot, "a"
.align 4
.long 0x1BADB002
.long 0
.long -(0x1BADB002)

.section .text
.code32
.global _start
.global interrupt_common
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

.macro ISR_NOERR vector
.global isr_stub_\vector
isr_stub_\vector:
    cld
    pushq $0
    pushq $\vector
    jmp interrupt_common
.endm

.macro ISR_ERR vector
.global isr_stub_\vector
isr_stub_\vector:
    cld
    pushq $\vector
    jmp interrupt_common
.endm

ISR_NOERR 0
ISR_NOERR 1
ISR_NOERR 2
ISR_NOERR 3
ISR_NOERR 4
ISR_NOERR 5
ISR_NOERR 6
ISR_NOERR 7
ISR_ERR   8
ISR_NOERR 9
ISR_ERR   10
ISR_ERR   11
ISR_ERR   12
ISR_ERR   13
ISR_ERR   14
ISR_NOERR 15
ISR_NOERR 16
ISR_ERR   17
ISR_NOERR 18
ISR_NOERR 19
ISR_NOERR 20
ISR_ERR   21
ISR_NOERR 22
ISR_NOERR 23
ISR_NOERR 24
ISR_NOERR 25
ISR_NOERR 26
ISR_NOERR 27
ISR_NOERR 28
ISR_NOERR 29
ISR_ERR   30
ISR_NOERR 31

.global isr_stub_default
isr_stub_default:
    cld
    pushq $0
    pushq $255
    jmp interrupt_common

interrupt_common:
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
    call InterruptDispatch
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
    addq $16, %rsp
    iretq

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

.global irq1_interrupt_stub
irq1_interrupt_stub:
    cld
    pushq $0
    pushq $0x21
    jmp interrupt_common

.global SaveKernelContext
# Saves the current ring-0 context. Returns 0 after saving and 1 after a
# later RestoreKernelContext resumes it. rdi = KernelContext*.
SaveKernelContext:
    movq %rsp, %rax
    addq $8, %rax
    movq %rax, 0(%rdi)
    movq (%rsp), %rax
    movq %rax, 8(%rdi)
    pushfq
    popq %rax
    movq %rax, 16(%rdi)
    movq %rbx, 24(%rdi)
    movq %rbp, 32(%rdi)
    movq %r12, 40(%rdi)
    movq %r13, 48(%rdi)
    movq %r14, 56(%rdi)
    movq %r15, 64(%rdi)
    movq $0, 72(%rdi)
    movq %cr3, %rax
    movq %rax, 80(%rdi)
    movq $0, 88(%rdi)
    xorl %eax, %eax
    ret

.global RestoreKernelContext
# Resumes a saved ring-0 context. rdi = KernelContext*. Never returns.
RestoreKernelContext:
    # Read the whole context before the address space changes.
    movq 8(%rdi), %r11
    movq 72(%rdi), %r10
    movq 0(%rdi), %rax
    movq 24(%rdi), %rbx
    movq 32(%rdi), %rbp
    movq 40(%rdi), %r12
    movq 48(%rdi), %r13
    movq 56(%rdi), %r14
    movq 64(%rdi), %r15
    movq 80(%rdi), %rcx
    movq %rcx, %cr3
    movq %rax, %rsp
    movq $0x202, %rax
    pushq %rax
    popfq
    movq %r10, %rdi
    movl $1, %eax
    jmp *%r11

.global EnterUserFromKernel
# Starts a user process from kernel mode. rdi = UserContext*, rsi = cr3.
# Uses the shared boot stack for the iret frame because it is mapped in every
# address space. Never returns.
EnterUserFromKernel:
    movq %rsi, %r10
    leaq stack_top(%rip), %rsp
    movq 18*8(%rdi), %rax
    pushq 19*8(%rdi)
    pushq %rax
    pushq 17*8(%rdi)
    pushq 16*8(%rdi)
    pushq 15*8(%rdi)
    # Stage the 15 general registers on the shared boot stack before CR3
    # changes, so the context pointer may live on any old kernel stack.
    pushq 0(%rdi)
    pushq 1*8(%rdi)
    pushq 2*8(%rdi)
    pushq 3*8(%rdi)
    pushq 4*8(%rdi)
    pushq 5*8(%rdi)
    pushq 6*8(%rdi)
    pushq 7*8(%rdi)
    pushq 8*8(%rdi)
    pushq 9*8(%rdi)
    pushq 10*8(%rdi)
    pushq 11*8(%rdi)
    pushq 12*8(%rdi)
    pushq 13*8(%rdi)
    pushq 14*8(%rdi)
    movq %r10, %cr3
    popq %rax
    popq %rcx
    popq %rdx
    popq %rbx
    popq %rbp
    popq %rsi
    popq %rdi
    popq %r8
    popq %r9
    popq %r10
    popq %r11
    popq %r12
    popq %r13
    popq %r14
    popq %r15
    iretq

.global EnterUserMode
# Arguments: rdi = address space root, rsi = entry, rdx = stack, rcx = initial rdi.
EnterUserMode:
    movq %rdi, %rax
    movq %rsi, %r8
    movq %rdx, %r9
    movq %rcx, %rsi
    movq %rax, %cr3
    movw $0x2B, %ax
    movw %ax, %ds
    movw %ax, %es
    pushq $0x2B
    pushq %r9
    pushfq
    orq $0x200, (%rsp)
    pushq $0x23
    pushq %r8
    # The launch contract starts every general register at zero except rdi,
    # which points to the startup info block.
    movq %rsi, %rdi
    xorq %rax, %rax
    xorq %rbx, %rbx
    xorq %rcx, %rcx
    xorq %rdx, %rdx
    xorq %rsi, %rsi
    xorq %rbp, %rbp
    xorq %r8, %r8
    xorq %r9, %r9
    xorq %r10, %r10
    xorq %r11, %r11
    xorq %r12, %r12
    xorq %r13, %r13
    xorq %r14, %r14
    xorq %r15, %r15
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
