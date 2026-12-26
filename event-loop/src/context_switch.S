.intel_syntax noprefix
.text
.global context_switch
.type context_switch, @function
context_switch:
    // No push/pop here: registers are saved/restored directly in the from/to
    // structs, so rsp stays untouched from `call context_switch`—leaving the
    // return address at [rsp] and the caller's rsp at [rsp + 8].

    // Save callee-saved registers into `from` (rdi)
    mov [rdi + 16], rbp
    mov [rdi + 24], rbx
    mov [rdi + 32], r12
    mov [rdi + 40], r13
    mov [rdi + 48], r14
    mov [rdi + 56], r15

    // Save return address ([rsp]) -> from->rip, and caller rsp (rsp + 8) -> from->rsp
    mov rax, [rsp]
    mov [rdi + 8], rax
    lea rax, [rsp + 8]
    mov [rdi + 0], rax

    // Load callee-saved registers from `to` (rsi)
    mov rbp, [rsi + 16]
    mov rbx, [rsi + 24]
    mov r12, [rsi + 32]
    mov r13, [rsi + 40]
    mov r14, [rsi + 48]
    mov r15, [rsi + 56]

    // Switch stack pointer and jump directly to to->rip
    mov rsp, [rsi + 0]
    jmp qword ptr [rsi + 8]

.section .note.GNU-stack,"",@progbits
