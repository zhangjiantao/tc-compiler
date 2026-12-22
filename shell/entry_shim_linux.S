/* entry_shim_linux.S - outermost entry jumped to by the game (Linux x86_64).
 * Game enters via jmp, not call: stack alignment is unknown. Align %rsp to 16
 * bytes before calling tc_main (SysV AMD64 ABI requires rsp % 16 == 0 before call).
 */
        .text

        .globl  __tc_entry
        .p2align 4
__tc_entry:
        andq    $-16, %rsp
        call    tc_main
        xorl    %edi, %edi
        call    thread_exit
        hlt
