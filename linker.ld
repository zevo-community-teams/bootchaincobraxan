```bash

/* Linker script for ZEVO Stages 00..04 (El Torito No-Emulation / ISO 9660 / x86-64) */
OUTPUT_FORMAT("elf64-x86-64")
OUTPUT_ARCH(i386:x86-64)
ENTRY(_start)

/* Non-overlapping stage budgets in bytes */
STAGE00_SIZE = 512;       /* 0x00007C00 .. 0x00007E00 (512 B, relocated to 0x0600)  */
STAGE01_SIZE = 10240;     /* 0x00008000 .. 0x0000A800 (10 KiB)                      */
STAGE02_SIZE = 24576;     /* 0x00010000 .. 0x00016000 (24 KiB)                      */
STAGE03_SIZE = 32768;     /* 0x00020000 .. 0x00028000 (32 KiB)                      */
STAGE04_SIZE = 131072;    /* 0x00100000 .. 0x00120000 (128 KiB = 4 x 32 KiB)        */

PHDRS
{
	stage00_phdr PT_LOAD FLAGS(7);
	stage01_phdr PT_LOAD FLAGS(7);
	stage02_phdr PT_LOAD FLAGS(7);
	stage03_phdr PT_LOAD FLAGS(7);
	stage04_phdr PT_LOAD FLAGS(7);
}

SECTIONS
{
	. = 0x00007C00;
	.boot_stage00 : AT(0x00007C00)
	{
		__stage00_start = .;
		KEEP(*zevo_scpu_stage00.o(.stage00_entry))
		*zevo_scpu_stage00.o(.text .text.* .rodata .rodata.* .data .data.* .data.rel.ro .data.rel.ro.*)
		__stage00_code_end = .;
		__stage00_used_bytes = __stage00_code_end - __stage00_start;

		ASSERT(__stage00_code_end <= (__stage00_start + STAGE00_SIZE - 2),
		       "Stage 00 exceeds 510-byte payload budget before 0xAA55 signature");

		. = __stage00_start + STAGE00_SIZE - 2;
		SHORT(0xAA55)
		. = MAX(., __stage00_start + STAGE00_SIZE);
		__stage00_end = .;
	} :stage00_phdr

	. = 0x00008000;
	.boot_stage01 : AT(0x00008000)
	{
		__stage01_start = .;
		KEEP(*zevo_scpu_stage01.o(.stage01_entry))
		*zevo_scpu_stage01.o(.text .text.* .rodata .rodata.* .data .data.* .data.rel.ro .data.rel.ro.*)
		. = ALIGN(8);
		__stage01_bss_start = .;
		*zevo_scpu_stage01.o(.bss .bss.* COMMON)
		. = ALIGN(8);
		__stage01_bss_end = .;
		__stage01_code_end = .;
		__stage01_used_bytes = __stage01_code_end - __stage01_start;

		ASSERT(__stage01_code_end <= (__stage01_start + STAGE01_SIZE),
		       "Stage 01 (.boot_stage01) exceeded 10240-byte budget");

		. = MAX(., __stage01_start + STAGE01_SIZE);
		__stage01_end = .;
	} :stage01_phdr

	. = 0x00010000;
	.boot_stage02 : AT(0x00010000)
	{
		__stage02_start = .;
		KEEP(*zevo_scpu_stage02.o(.stage02_entry))
		*zevo_scpu_stage02.o(.text .text.* .rodata .rodata.* .data .data.* .data.rel.ro .data.rel.ro.*)
		. = ALIGN(16);
		__stage02_bss_start = .;
		*zevo_scpu_stage02.o(.bss .bss.* COMMON)
		. = ALIGN(16);
		__stage02_bss_end = .;
		__stage02_code_end = .;
		__stage02_used_bytes = __stage02_code_end - __stage02_start;

		ASSERT(__stage02_code_end <= (__stage02_start + STAGE02_SIZE),
		       "Stage 02 (.boot_stage02) exceeded 24576-byte budget");

		. = MAX(., __stage02_start + STAGE02_SIZE);
		__stage02_end = .;
	} :stage02_phdr

	. = 0x00020000;
	.boot_stage03 : AT(0x00020000)
	{
		__stage03_start = .;
		KEEP(*zevo_scpu_stage03.o(.stage03_entry))
		*zevo_scpu_stage03.o(.text .text.* .rodata .rodata.* .data .data.* .data.rel.ro .data.rel.ro.*)
		. = ALIGN(16);
		__stage03_bss_start = .;
		*zevo_scpu_stage03.o(.bss .bss.* COMMON)
		. = ALIGN(16);
		__stage03_bss_end = .;
		__stage03_code_end = .;
		__stage03_used_bytes = __stage03_code_end - __stage03_start;

		ASSERT(__stage03_code_end <= (__stage03_start + STAGE03_SIZE),
		       "Stage 03 (.boot_stage03) exceeded 32768-byte budget");

		. = MAX(., __stage03_start + STAGE03_SIZE);
		__stage03_end = .;
	} :stage03_phdr

	. = 0x00100000;
	.stage04_kernel : AT(0x00100000)
	{
		__stage04_start = .;
		KEEP(*kmain.o(.kmain_entry))
		*(.text .text.*)
		*(.rodata .rodata.*)
		*(.data .data.*)
		. = ALIGN(16);
		__stage04_bss_start = .;
		*(.bss .bss.* COMMON)
		. = ALIGN(16);
		__stage04_bss_end = .;
		__stage04_code_end = .;
		__stage04_used_bytes = __stage04_code_end - __stage04_start;

		ASSERT(__stage04_code_end <= (__stage04_start + STAGE04_SIZE),
		       "Stage 04 exceeds 131072-byte budget");

		. = MAX(., __stage04_start + STAGE04_SIZE);
		__stage04_end = .;
	} :stage04_phdr

	/DISCARD/ :
	{
		*(.eh_frame)
		*(.eh_frame_hdr)
		*(.comment)
		*(.note)
		*(.note.GNU-stack)
		*(.note.gnu.property)
		*(.note.ABI-tag)
		*(.gnu.attributes)
		*(.rela.*)
	}
}

```
