/* zevo_scpu_stage03.c — Stage 03 pure 64-bit long-mode stage calling kmain */

extern void kmain(void);

__attribute__((section(".stage03_entry"), naked, used)) void stage03_entry(void) {
	__asm__ __volatile__ (
			".code64\n\t"
			".global stage03_entry\n\t"
			".type stage03_entry, @function\n\t"

			"    cli\n\t"
			"    movw $0x10, %%ax\n\t"
			"    movw %%ax, %%ds\n\t"
			"    movw %%ax, %%es\n\t"
			"    movw %%ax, %%fs\n\t"
			"    movw %%ax, %%gs\n\t"
			"    movw %%ax, %%ss\n\t"
			"    movq $0x0000000000080000, %%rsp\n\t"
			"    cld\n\t"

			"    testb %%dl, %%dl\n\t"
			"    jz   .L_s03_keep_dl\n\t"
			"    movb %%dl, 0x0500\n\t"
			".L_s03_keep_dl:\n\t"
			"    movb $'3', 0x0501\n\t"

			"    movw $0x2F36, 0x000B801C\n\t"
			"    movw $0x2F34, 0x000B801E\n\t"

			"    movb $'6', %%dil\n\t"
			"    call .L_s03_uart_putc64\n\t"
			"    movb $'4', %%dil\n\t"
			"    call .L_s03_uart_putc64\n\t"

			"    movabsq %[kmain_fn], %%rax\n\t"
			"    call  *%%rax\n\t"

			".L_s03_halt64:\n\t"
			"    cli\n\t"
			"    hlt\n\t"
			"    jmp .L_s03_halt64\n\t"

			".L_s03_uart_putc64:\n\t"
			"    pushq %%rax\n\t"
			"    pushq %%rdx\n\t"
			"    movw $0x03FD, %%dx\n\t"
			".L_s03_uart_wait64:\n\t"
			"    inb  %%dx, %%al\n\t"
			"    testb $0x20, %%al\n\t"
			"    jz   .L_s03_uart_wait64\n\t"
			"    movw $0x03F8, %%dx\n\t"
			"    movb %%dil, %%al\n\t"
			"    outb %%al, %%dx\n\t"
			"    popq %%rdx\n\t"
			"    popq %%rax\n\t"
			"    ret\n\t"
			:
			: [kmain_fn] "i" (kmain)
			: "memory", "cc", "rax", "rdx", "rdi"
	);
}
