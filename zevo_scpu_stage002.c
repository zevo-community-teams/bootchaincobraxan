/* zevo_scpu_stage02.c — Stage 02 32-bit protected mode to 64-bit long mode transition */

extern void stage03_entry(void);

__attribute__((section(".stage02_entry"), naked, used)) void stage02_entry(void) {
	__asm__ __volatile__ (
			".code32\n\t"
			".global stage02_entry\n\t"
			".type stage02_entry, @function\n\t"

			"    cli\n\t"
			"    movw $0x10, %%ax\n\t"
			"    movw %%ax, %%ds\n\t"
			"    movw %%ax, %%es\n\t"
			"    movw %%ax, %%fs\n\t"
			"    movw %%ax, %%gs\n\t"
			"    movw %%ax, %%ss\n\t"
			"    movl $0x00007C00, %%esp\n\t"
			"    cld\n\t"

			"    testb %%dl, %%dl\n\t"
			"    jz   .L_s02_keep_dl\n\t"
			"    movb %%dl, 0x0500\n\t"
			".L_s02_keep_dl:\n\t"
			"    movb $'2', 0x0501\n\t"
			"    movw $0x1F53, 0x000B8014\n\t"
			"    movw $0x1F32, 0x000B8016\n\t"
			"    movb $'S', %%al\n\t"
			"    call .L_s02_uart_putc32\n\t"
			"    movb $'2', %%al\n\t"
			"    call .L_s02_uart_putc32\n\t"

			/* Verify CPUID extended range and AMD64 Long Mode bit (CPUID.80000001H:EDX[29]) */
			"    movl $0x80000000, %%eax\n\t"
			"    cpuid\n\t"
			"    cmpl $0x80000001, %%eax\n\t"
			"    jb   .L_s02_err_nolm\n\t"
			"    movl $0x80000001, %%eax\n\t"
			"    cpuid\n\t"
			"    testl $0x20000000, %%edx\n\t"
			"    jz   .L_s02_err_nolm\n\t"

			/* Zero 6 pages (24 KiB) at 0x00070000 for PML4, PDPT, and 4x 2MiB PDs */
			"    movl $0x00070000, %%edi\n\t"
			"    movl $(6 * 4096 / 4), %%ecx\n\t"
			"    xorl %%eax, %%eax\n\t"
			"    rep stosl\n\t"

			/* Wire PML4[0] -> PDPT (0x71003) and PDPT[0..3] -> PDs (0x72003..0x75003) */
			"    movl $0x00071003, 0x00070000\n\t"
			"    movl $0x00072003, 0x00071000\n\t"
			"    movl $0x00073003, 0x00071008\n\t"
			"    movl $0x00074003, 0x00071010\n\t"
			"    movl $0x00075003, 0x00071018\n\t"

			/* Identity-map 4 GiB using 2048 x 2 MiB pages */
			"    movl $0x00072000, %%edi\n\t"
			"    movl $0x00000083, %%eax\n\t"
			"    xorl %%edx, %%edx\n\t"
			"    movl $2048, %%ecx\n\t"
			".L_s02_fill_pd:\n\t"
			"    movl %%eax, (%%edi)\n\t"
			"    movl %%edx, 4(%%edi)\n\t"
			"    addl $0x00200000, %%eax\n\t"
			"    adcl $0, %%edx\n\t"
			"    addl $8, %%edi\n\t"
			"    decl %%ecx\n\t"
			"    jnz  .L_s02_fill_pd\n\t"

			/* Load CR3, enable CR4.PAE (bit 5), IA32_EFER.LME (bit 8), and CR0.PG (bit 31) */
			"    movl $0x00070000, %%eax\n\t"
			"    movl %%eax, %%cr3\n\t"

			"    movl %%cr4, %%eax\n\t"
			"    orl  $0x00000020, %%eax\n\t"
			"    movl %%eax, %%cr4\n\t"

			"    movl $0xC0000080, %%ecx\n\t"
			"    rdmsr\n\t"
			"    orl  $0x00000100, %%eax\n\t"
			"    wrmsr\n\t"

			"    movl %%cr0, %%eax\n\t"
			"    orl  $0x80000000, %%eax\n\t"
			"    movl %%eax, %%cr0\n\t"

			"    lgdtl .L_s02_gdt64_ptr\n\t"
			"    ljmpl $0x08, $.L_s02_lm64_entry\n\t"

			".L_s02_uart_putc32:\n\t"
			"    pushl %%eax\n\t"
			"    pushl %%edx\n\t"
			"    movb %%al, %%ah\n\t"
			"    movw $0x03FD, %%dx\n\t"
			".L_s02_uart_wait32:\n\t"
			"    inb  %%dx, %%al\n\t"
			"    testb $0x20, %%al\n\t"
			"    jz   .L_s02_uart_wait32\n\t"
			"    movw $0x03F8, %%dx\n\t"
			"    movb %%ah, %%al\n\t"
			"    outb %%al, %%dx\n\t"
			"    popl %%edx\n\t"
			"    popl %%eax\n\t"
			"    ret\n\t"

			".L_s02_err_nolm:\n\t"
			"    movb $'3', 0x0501\n\t"
			"    movw $0x4F45, 0x000B8014\n\t"
			"    movw $0x4F33, 0x000B8016\n\t"
			"    movb $'E', %%al\n\t"
			"    call .L_s02_uart_putc32\n\t"
			"    movb $'3', %%al\n\t"
			"    call .L_s02_uart_putc32\n\t"
			".L_s02_halt32:\n\t"
			"    cli\n\t"
			"    hlt\n\t"
			"    jmp .L_s02_halt32\n\t"

			".p2align 4\n\t"
			".L_s02_gdt64_start:\n\t"
			"    .quad 0x0000000000000000\n\t"
			"    .quad 0x00AF9A000000FFFF\n\t"
			"    .quad 0x00CF92000000FFFF\n\t"
			".L_s02_gdt64_end:\n\t"

			".p2align 2\n\t"
			".L_s02_gdt64_ptr:\n\t"
			"    .word .L_s02_gdt64_end - .L_s02_gdt64_start - 1\n\t"
			"    .long .L_s02_gdt64_start\n\t"

			".code64\n\t"
			".L_s02_lm64_entry:\n\t"
			"    movw $0x10, %%ax\n\t"
			"    movw %%ax, %%ds\n\t"
			"    movw %%ax, %%es\n\t"
			"    movw %%ax, %%fs\n\t"
			"    movw %%ax, %%gs\n\t"
			"    movw %%ax, %%ss\n\t"
			"    movq $0x0000000000080000, %%rsp\n\t"
			"    cld\n\t"

			"    movb $'L', 0x0501\n\t"
			"    movw $0x2F4C, 0x000B8018\n\t"
			"    movw $0x2F36, 0x000B801A\n\t"

			"    movw $0x03FD, %%dx\n\t"
			".L_s02_u64_w1:\n\t"
			"    inb  %%dx, %%al\n\t"
			"    testb $0x20, %%al\n\t"
			"    jz   .L_s02_u64_w1\n\t"
			"    movw $0x03F8, %%dx\n\t"
			"    movb $'L', %%al\n\t"
			"    outb %%al, %%dx\n\t"

			"    movw $0x03FD, %%dx\n\t"
			".L_s02_u64_w2:\n\t"
			"    inb  %%dx, %%al\n\t"
			"    testb $0x20, %%al\n\t"
			"    jz   .L_s02_u64_w2\n\t"
			"    movw $0x03F8, %%dx\n\t"
			"    movb $'6', %%al\n\t"
			"    outb %%al, %%dx\n\t"

			"    movabsq %[s03_entry], %%rax\n\t"
			"    xorq %%rdx, %%rdx\n\t"
			"    movb 0x0500, %%dl\n\t"
			"    jmp  *%%rax\n\t"
			:
			: [s03_entry] "i" (stage03_entry)
			: "memory", "cc", "rax", "rbx", "rcx", "rdx", "rsi", "rdi"
	);
}
