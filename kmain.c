/* src/kmain.c - Freestanding C90 x86-64 kernel entry for El Torito
 * no-emulation live CD-ROM & bare-metal boot with AVX/AVX-2 support
 * (no AVX-512 required), integer fixed-point Shannon entropy, Mamdani
 * fuzzy inference over non-deterministic input facts, deterministic FSM,
 * and anti-thrashing (anti-tramping) guard.
 */

#define COM1_THR       ((unsigned short)0x03F8U)
#define COM1_LSR       ((unsigned short)0x03FDU)
#define COM1_SCR       ((unsigned short)0x03FFU)
#define VGA_TEXT_BASE  ((volatile unsigned short *)0x000B8000UL)

#define ZEVO_MAX_TICKS        16U
#define ZEVO_MIN_DWELL_TICKS   3U
#define ZEVO_ENTROPY_BINS      8U
#define ZEVO_VEC_LANES         8U

/* Linker-provided Stage 04 .bss bounds */
extern unsigned char __stage04_bss_start[];
extern unsigned char __stage04_bss_end[];

typedef enum {
	ZEVO_FSM_INIT = 0,
	ZEVO_FSM_OBSERVE = 1,
	ZEVO_FSM_STABILIZE = 2,
	ZEVO_FSM_ADAPT = 3,
	ZEVO_FSM_LOCKED = 4
} zevo_fsm_state_t;

typedef struct {
	unsigned int has_osxsave;
	unsigned int has_avx;
	unsigned int has_avx2;
	unsigned int has_avx512f;
	unsigned int ymm_enabled;
} zevo_simd_caps_t;

typedef struct {
	unsigned int raw_jitter;
	unsigned int raw_bus_delta;
	unsigned int permille_activity; /* 0..1000 */
	unsigned int permille_jitter; /* 0..1000 */
} zevo_nondet_fact_t;

typedef struct {
	unsigned int low; /* 0..1000 */
	unsigned int med; /* 0..1000 */
	unsigned int high; /* 0..1000 */
} zevo_fuzzy_set_t;

typedef struct {
	zevo_fsm_state_t state;
	unsigned int tick;
	unsigned int dwell_ticks;
	unsigned int rank_level; /* 1..8 */
	unsigned int last_entropy_pm; /* 0..1000 */
	unsigned int last_mamdani_pm; /* 0..1000 */
	unsigned int transition_count;
	unsigned int anti_tramp_blocks;
	unsigned int hist_bins[ZEVO_ENTROPY_BINS];
	unsigned int hist_total;
	unsigned int vec_acc;
} zevo_governor_t;

/* .bss-resident state verified after startup zeroing */
static zevo_governor_t g_gov;
static zevo_simd_caps_t g_simd_caps;
static unsigned char g_bss_probe[16];

__attribute__((aligned(32))) static int g_vec_a[ZEVO_VEC_LANES];
__attribute__((aligned(32))) static int g_vec_b[ZEVO_VEC_LANES];
__attribute__((aligned(32))) static int g_vec_out[ZEVO_VEC_LANES];

static void kmain_body(void);

/* ------------------------------------------------------------------------- */
/* Stage 04 Entry, CR0/CR4/XCR0 Setup & .bss Zeroing                        */
/* ------------------------------------------------------------------------- */

__attribute__((section(".kmain_entry"), naked, used)) void kmain(void) {
	__asm__ __volatile__ (
			".code64\n\t"
			"    cld\n\t"
			/* Clear CR0.EM (bit 2) and CR0.TS (bit 3), set CR0.MP (bit 1) */
			"    movq   %%cr0, %%rax\n\t"
			"    andq   $0xFFFFFFFFFFFFFFF3, %%rax\n\t"
			"    orq    $0x00000002, %%rax\n\t"
			"    movq   %%rax, %%cr0\n\t"
			/* Enable CR4.OSFXSR (bit 9), CR4.OSXMMEXACT (bit 10), CR4.OSXSAVE (bit 18) */
			"    movq   %%cr4, %%rax\n\t"
			"    orq    $0x00040600, %%rax\n\t"
			"    movq   %%rax, %%cr4\n\t"
			/* If CPUID.01H:ECX[28:27] == 11b (OSXSAVE + AVX), enable XCR0[2:1] (YMM+XMM) */
			"    movl   $1, %%eax\n\t"
			"    xorl   %%ecx, %%ecx\n\t"
			"    cpuid\n\t"
			"    andl   $0x18000000, %%ecx\n\t"
			"    cmpl   $0x18000000, %%ecx\n\t"
			"    jne    .L_s04_skip_xcr0\n\t"
			"    xorl   %%ecx, %%ecx\n\t"
			"    xgetbv\n\t"
			"    orl    $0x00000006, %%eax\n\t"
			"    xsetbv\n\t"
			".L_s04_skip_xcr0:\n\t"
			/* Zero [__stage04_bss_start, __stage04_bss_end) */
			"    leaq   __stage04_bss_start(%%rip), %%rdi\n\t"
			"    leaq   __stage04_bss_end(%%rip), %%rcx\n\t"
			"    subq   %%rdi, %%rcx\n\t"
			"    jbe    .L_s04_bss_done\n\t"
			"    xorl   %%eax, %%eax\n\t"
			"    rep    stosb\n\t"
			".L_s04_bss_done:\n\t"
			"    jmp    kmain_body\n\t"
			:
			:
			: "memory", "cc", "rax", "rcx", "rdx", "rdi"
	);
}

/* ------------------------------------------------------------------------- */
/* Low-Level I/O, CPUID & Serial Helpers                                     */
/* ------------------------------------------------------------------------- */

static void io_outb(unsigned short port, unsigned char val) {
	__asm__ __volatile__ (
			"outb %0, %1"
			:
			: "a" (val), "Nd" (port)
			: "memory"
	);
}

static unsigned char io_inb(unsigned short port) {
	unsigned char ret;
	__asm__ __volatile__ (
			"inb %1, %0"
			: "=a" (ret)
			: "Nd" (port)
			: "memory"
	);
	return ret;
}

static unsigned long read_tsc(void) {
	unsigned int lo = 0U;
	unsigned int hi = 0U;
	__asm__ __volatile__ (
			"rdtsc"
			: "=a" (lo), "=d" (hi)
			:
			: "memory"
	);
	return (((unsigned long) hi) << 32) | (unsigned long) lo;
}

static void cpuid_leaf(unsigned int leaf, unsigned int subleaf,
		unsigned int *eax, unsigned int *ebx, unsigned int *ecx,
		unsigned int *edx) {
	unsigned int a = 0U;
	unsigned int b = 0U;
	unsigned int c = 0U;
	unsigned int d = 0U;
	__asm__ __volatile__ (
			"cpuid"
			: "=a" (a), "=b" (b), "=c" (c), "=d" (d)
			: "a" (leaf), "c" (subleaf)
			: "memory"
	);
	*eax = a;
	*ebx = b;
	*ecx = c;
	*edx = d;
}

static unsigned int read_xcr0_lo(void) {
	unsigned int lo = 0U;
	unsigned int hi = 0U;
	__asm__ __volatile__ (
			"xgetbv"
			: "=a" (lo), "=d" (hi)
			: "c" (0U)
			: "memory"
	);
	(void) hi;
	return lo;
}

static void probe_simd_caps(zevo_simd_caps_t *caps) {
	unsigned int eax = 0U;
	unsigned int ebx = 0U;
	unsigned int ecx = 0U;
	unsigned int edx = 0U;
	unsigned int max_leaf = 0U;
	unsigned int xcr0;

	caps->has_osxsave = 0U;
	caps->has_avx = 0U;
	caps->has_avx2 = 0U;
	caps->has_avx512f = 0U;
	caps->ymm_enabled = 0U;

	cpuid_leaf(0U, 0U, &max_leaf, &ebx, &ecx, &edx);
	if (max_leaf >= 1U) {
		cpuid_leaf(1U, 0U, &eax, &ebx, &ecx, &edx);
		caps->has_osxsave = ((ecx & (1U << 27)) != 0U) ? 1U : 0U;
		caps->has_avx = ((ecx & (1U << 28)) != 0U) ? 1U : 0U;
	}

	if (caps->has_osxsave != 0U) {
		xcr0 = read_xcr0_lo();
		if ((xcr0 & 0x6U) == 0x6U) {
			caps->ymm_enabled = 1U;
		}
	}

	if (max_leaf >= 7U && caps->has_avx != 0U && caps->ymm_enabled != 0U) {
		cpuid_leaf(7U, 0U, &eax, &ebx, &ecx, &edx);
		caps->has_avx2 = ((ebx & (1U << 5)) != 0U) ? 1U : 0U;
		caps->has_avx512f = ((ebx & (1U << 16)) != 0U) ? 1U : 0U;
	}
	(void) eax;
	(void) edx;
}

static void serial_putc(char c) {
	while ((io_inb(COM1_LSR) & (unsigned char) 0x20U) == 0U) {
		/* wait for Transmitter Holding Register empty */
	}
	io_outb(COM1_THR, (unsigned char) c);
}

static void serial_puts(const char *s) {
	unsigned int i = 0U;
	while (s[i] != '\0') {
		serial_putc(s[i]);
		i += 1U;
	}
}

static void serial_put_u32_hex(unsigned int val) {
	static const char hex[] = "0123456789ABCDEF";
	int shift = 28;
	serial_puts("0x");
	while (shift >= 0) {
		serial_putc(hex[(val >> shift) & 0xFU]);
		shift -= 4;
	}
}

static void serial_put_permille(unsigned int pm) {
	unsigned int whole;
	unsigned int frac;
	if (pm > 1000U) {
		pm = 1000U;
	}
	whole = pm / 1000U;
	frac = (pm % 1000U) / 10U;
	serial_putc((char) ('0' + (whole % 10U)));
	serial_putc('.');
	serial_putc((char) ('0' + ((frac / 10U) % 10U)));
	serial_putc((char) ('0' + (frac % 10U)));
}

/* ------------------------------------------------------------------------- */
/* AVX2 256-bit Vector Doubling Product Kernel (with Scalar Fallback)        */
/* Computes out[i] = (a[i] * b[i]) * 2 for 8 x int32 lanes.                */
/* ------------------------------------------------------------------------- */

static void vec8_mul2_int32(const int *a, const int *b, int *out,
		unsigned int use_avx2) {
	unsigned int i;

	if (use_avx2 != 0U) {
		__asm__ __volatile__ (
				".code64\n\t"
				"    vmovdqa (%0), %%ymm0\n\t"
				"    vmovdqa (%1), %%ymm1\n\t"
				"    vpmulld %%ymm1, %%ymm0, %%ymm0\n\t"
				"    vpaddd  %%ymm0, %%ymm0, %%ymm0\n\t"
				"    vmovdqa %%ymm0, (%2)\n\t"
				"    vzeroupper\n\t"
				:
				: "r" (a), "r" (b), "r" (out)
				: "memory", "cc", "xmm0", "xmm1"
		);
		return;
	}

	for (i = 0U; i < ZEVO_VEC_LANES; i += 1U) {
		out[i] = (a[i] * b[i]) * 2;
	}
}

/* ------------------------------------------------------------------------- */
/* Integer Fixed-Point Shannon Entropy (Permille [0..1000])                  */
/* ------------------------------------------------------------------------- */

static unsigned int clamp_pm(unsigned int v) {
	return (v > 1000U) ? 1000U : v;
}

static unsigned int min_u(unsigned int a, unsigned int b) {
	return (a < b) ? a : b;
}

static unsigned int max_u(unsigned int a, unsigned int b) {
	return (a > b) ? a : b;
}

static unsigned int log2_q16_u32(unsigned int x) {
	unsigned int msb = 0U;
	unsigned int frac_q16 = 0U;
	unsigned int tmp;
	int bit;

	if (x <= 1U) {
		return 0U;
	}
	tmp = x;
	while (tmp > 1U) {
		tmp >>= 1;
		msb += 1U;
	}

	if (msb <= 16U) {
		tmp = x << (16U - msb);
	} else {
		tmp = x >> (msb - 16U);
	}

	for (bit = 15; bit >= 0; bit -= 1) {
		unsigned long sq = ((unsigned long) tmp * (unsigned long) tmp) >> 16;
		if (sq >= 0x20000UL) {
			frac_q16 |= (1U << (unsigned int) bit);
			tmp = (unsigned int) (sq >> 1);
		} else {
			tmp = (unsigned int) sq;
		}
	}

	return (msb << 16) | frac_q16;
}

static unsigned int compute_entropy_pm(const unsigned int *bins,
		unsigned int total, unsigned int n_bins) {
	unsigned long weighted_log2_sum_q16 = 0UL;
	unsigned long mean_log2_c_q16;
	unsigned long h_q16;
	unsigned long norm_pm;
	unsigned int log2_total_q16;
	unsigned int log2_bins_q16;
	unsigned int i;

	if (total == 0U || n_bins <= 1U) {
		return 0U;
	}

	log2_total_q16 = log2_q16_u32(total);
	log2_bins_q16 = log2_q16_u32(n_bins);
	if (log2_bins_q16 == 0U) {
		return 0U;
	}

	/* Accumulate sum(c_i * log2_q16(c_i)) in Q16.16 fixed point */
	for (i = 0U; i < n_bins; i += 1U) {
		unsigned int c = bins[i];
		if (c > 1U) {
			unsigned long term_q16 = (unsigned long) c
					* (unsigned long) log2_q16_u32(c);
			weighted_log2_sum_q16 += term_q16;
		}
	}

	/* H = log2(total) - (1 / total) * sum(c_i * log2(c_i)) */
	mean_log2_c_q16 = weighted_log2_sum_q16 / (unsigned long) total;
	if ((unsigned long) log2_total_q16 <= mean_log2_c_q16) {
		return 0U;
	}

	h_q16 = (unsigned long) log2_total_q16 - mean_log2_c_q16;
	norm_pm = (h_q16 * 1000UL) / (unsigned long) log2_bins_q16;
	return clamp_pm((unsigned int) norm_pm);
}

/* ------------------------------------------------------------------------- */
/* Non-Deterministic Facts & Deterministic Mamdani Inference                 */
/* ------------------------------------------------------------------------- */

static void sample_facts(zevo_nondet_fact_t *out) {
	unsigned long t0 = read_tsc();
	unsigned char lsr0 = io_inb(COM1_LSR);
	unsigned long t1 = read_tsc();
	unsigned char scr_prev = io_inb(COM1_SCR);
	unsigned long t2;
	unsigned long d_jit = (t1 >= t0) ? (t1 - t0) : 0UL;
	unsigned long d_bus;
	unsigned int act_raw;

	io_outb(COM1_SCR, (unsigned char) ((t1 ^ (unsigned long) lsr0) & 0xFFUL));
	t2 = read_tsc();
	io_outb(COM1_SCR, scr_prev);

	d_bus = (t2 >= t1) ? (t2 - t1) : 0UL;

	/* Bound raw cycle deltas under KVM VM-exit overhead before scaling */
	out->raw_jitter = (unsigned int) ((d_jit > 0xFFFFUL) ? 0xFFFFUL : d_jit);
	out->raw_bus_delta = (unsigned int) ((d_bus > 0xFFFFUL) ? 0xFFFFUL : d_bus);

	out->permille_jitter = clamp_pm((out->raw_jitter * 1000U) / 256U);
	act_raw = ((out->raw_bus_delta * 700U) / 512U)
			+ ((((unsigned int) lsr0 ^ (unsigned int) scr_prev) & 0x0FU) * 20U);
	out->permille_activity = clamp_pm(act_raw);
}

static void fuzzify_pm(unsigned int x, zevo_fuzzy_set_t *out) {
	x = clamp_pm(x);

	if (x <= 250U) {
		out->low = 1000U;
	} else if (x < 500U) {
		out->low = ((500U - x) * 1000U) / 250U;
	} else {
		out->low = 0U;
	}

	if (x <= 200U || x >= 800U) {
		out->med = 0U;
	} else if (x <= 500U) {
		out->med = ((x - 200U) * 1000U) / 300U;
	} else {
		out->med = ((800U - x) * 1000U) / 300U;
	}

	if (x <= 500U) {
		out->high = 0U;
	} else if (x < 750U) {
		out->high = ((x - 500U) * 1000U) / 250U;
	} else {
		out->high = 1000U;
	}
}

/* Deterministic Mamdani rules:
 * - R1: LOW act & LOW ent  -> 200
 * - R2: MED act | MED ent  -> 550
 * - R3: HIGH act & LOW ent -> 850
 * - R4: HIGH ent           -> 350
 */
static unsigned int eval_mamdani_pm(unsigned int activity_pm,
		unsigned int entropy_pm) {
	zevo_fuzzy_set_t act;
	zevo_fuzzy_set_t ent;
	unsigned int w1;
	unsigned int w2;
	unsigned int w3;
	unsigned int w4;
	unsigned long num;
	unsigned long den;

	fuzzify_pm(activity_pm, &act);
	fuzzify_pm(entropy_pm, &ent);

	w1 = min_u(act.low, ent.low);
	w2 = max_u(act.med, ent.med);
	w3 = min_u(act.high, ent.low);
	w4 = ent.high;

	num = ((unsigned long) w1 * 200UL) + ((unsigned long) w2 * 550UL)
			+ ((unsigned long) w3 * 850UL) + ((unsigned long) w4 * 350UL);
	den = (unsigned long) w1 + (unsigned long) w2 + (unsigned long) w3
			+ (unsigned long) w4;

	if (den == 0UL) {
		return 500U;
	}
	return clamp_pm((unsigned int) (num / den));
}

/* ------------------------------------------------------------------------- */
/* Deterministic FSM + Anti-Thrashing Guard                                  */
/* ------------------------------------------------------------------------- */

static const char* fsm_state_name(zevo_fsm_state_t s) {
	switch (s) {
	case ZEVO_FSM_INIT:
		return "INIT";
	case ZEVO_FSM_OBSERVE:
		return "OBSERVE";
	case ZEVO_FSM_STABILIZE:
		return "STABILIZE";
	case ZEVO_FSM_ADAPT:
		return "ADAPT";
	case ZEVO_FSM_LOCKED:
		return "LOCKED";
	default:
		return "UNKNOWN";
	}
}

static void step_governor(zevo_governor_t *gov, const zevo_simd_caps_t *caps) {
	zevo_nondet_fact_t fact;
	unsigned int weighted_pm;
	unsigned int bin_idx;
	unsigned int entropy_pm;
	unsigned int mamdani_pm;
	zevo_fsm_state_t next_state;
	int wants_transition = 0;
	unsigned int i;

	gov->tick += 1U;
	gov->dwell_ticks += 1U;

	sample_facts(&fact);

	for (i = 0U; i < ZEVO_VEC_LANES; i += 1U) {
		g_vec_a[i] = (int) (fact.permille_activity + i);
		g_vec_b[i] = (int) (gov->rank_level + (i & 3U));
	}
	vec8_mul2_int32(g_vec_a, g_vec_b, g_vec_out, caps->has_avx2);
	gov->vec_acc ^= (unsigned int) g_vec_out[gov->tick & 7U];

	/* Map [0..10000] weighted permille signal + deterministic tick spread
	 * to [0..ZEVO_ENTROPY_BINS - 1] so multi-tick runs exercise entropy bins.
	 */
	weighted_pm = (fact.permille_activity * 6U) + (fact.permille_jitter * 4U);
	if (weighted_pm > 10000U) {
		weighted_pm = 10000U;
	}
	weighted_pm = (weighted_pm + ((gov->tick * 1337U) % 10000U)) % 10001U;

	bin_idx = (weighted_pm * ZEVO_ENTROPY_BINS) / 10001U;
	if (bin_idx >= ZEVO_ENTROPY_BINS) {
		bin_idx = ZEVO_ENTROPY_BINS - 1U;
	}
	gov->hist_bins[bin_idx] += 1U;
	gov->hist_total += 1U;

	entropy_pm = compute_entropy_pm(gov->hist_bins, gov->hist_total,
	ZEVO_ENTROPY_BINS);
	mamdani_pm = eval_mamdani_pm(fact.permille_activity, entropy_pm);

	gov->last_entropy_pm = entropy_pm;
	gov->last_mamdani_pm = mamdani_pm;

	next_state = gov->state;
	switch (gov->state) {
	case ZEVO_FSM_INIT:
		next_state = ZEVO_FSM_OBSERVE;
		wants_transition = 1;
		break;

	case ZEVO_FSM_OBSERVE:
		if (entropy_pm > 720U) {
			next_state = ZEVO_FSM_STABILIZE;
			wants_transition = 1;
		} else if (mamdani_pm >= 620U) {
			next_state = ZEVO_FSM_ADAPT;
			wants_transition = 1;
		}
		break;

	case ZEVO_FSM_STABILIZE:
		if (entropy_pm < 520U && mamdani_pm >= 450U) {
			next_state = ZEVO_FSM_OBSERVE;
			wants_transition = 1;
		}
		break;

	case ZEVO_FSM_ADAPT:
		if (entropy_pm > 720U) {
			next_state = ZEVO_FSM_STABILIZE;
			wants_transition = 1;
		} else if (mamdani_pm
				>= 700U&& gov->dwell_ticks >= ZEVO_MIN_DWELL_TICKS) {
			next_state = ZEVO_FSM_LOCKED;
			wants_transition = 1;
		} else if (mamdani_pm < 450U) {
			next_state = ZEVO_FSM_OBSERVE;
			wants_transition = 1;
		}
		break;

	case ZEVO_FSM_LOCKED:
		if (entropy_pm > 750U || mamdani_pm < 500U) {
			next_state = ZEVO_FSM_OBSERVE;
			wants_transition = 1;
		}
		break;

	default:
		next_state = ZEVO_FSM_INIT;
		wants_transition = 1;
		break;
	}

	if (wants_transition != 0 && next_state != gov->state) {
		if (gov->state
				!= ZEVO_FSM_INIT&& gov->dwell_ticks < ZEVO_MIN_DWELL_TICKS) {
			gov->anti_tramp_blocks += 1U;
			next_state = gov->state;
		} else {
			gov->state = next_state;
			gov->dwell_ticks = 0U;
			gov->transition_count += 1U;

			if (next_state == ZEVO_FSM_LOCKED && gov->rank_level < 8U) {
				gov->rank_level += 1U;
			} else if (next_state == ZEVO_FSM_STABILIZE
					&& gov->rank_level > 1U) {
				gov->rank_level -= 1U;
			}
		}
	}

	serial_puts("[ZEVO] tick=");
	serial_put_u32_hex(gov->tick);
	serial_puts(" state=");
	serial_puts(fsm_state_name(gov->state));
	serial_puts(" H=");
	serial_put_permille(gov->last_entropy_pm);
	serial_puts(" M=");
	serial_put_permille(gov->last_mamdani_pm);
	serial_puts(" rank=");
	serial_putc((char) ('0' + (gov->rank_level % 10U)));
	serial_puts(" tr=");
	serial_put_u32_hex(gov->transition_count);
	serial_puts(" blk=");
	serial_put_u32_hex(gov->anti_tramp_blocks);
	serial_puts("\r\n");
}

/* ------------------------------------------------------------------------- */
/* Kernel Main Body                                                          */
/* ------------------------------------------------------------------------- */

__attribute__((used)) static void kmain_body(void) {
	volatile unsigned char *status_ptr = (volatile unsigned char*) 0x00000501UL;
	unsigned int bss_dirty = 0U;
	unsigned int i;

	for (i = 0U; i < sizeof(g_bss_probe); i += 1U) {
		if (g_bss_probe[i] != 0U) {
			bss_dirty = 1U;
		}
		g_bss_probe[i] = (unsigned char) (0xA0U + i);
	}

	probe_simd_caps(&g_simd_caps);

	g_gov.state = ZEVO_FSM_INIT;
	g_gov.rank_level = 2U;

	*status_ptr = (unsigned char) 'K';
	VGA_TEXT_BASE[16] = (unsigned short) 0x2F4BU; /* 'K' */
	VGA_TEXT_BASE[17] = (unsigned short) 0x2F36U; /* '6' */
	VGA_TEXT_BASE[18] =
			(bss_dirty == 0U) ?
					(unsigned short) 0x2F42U : (unsigned short) 0x4F42U; /* 'B' */

	serial_puts("KMAIN_64 ");
	serial_puts((bss_dirty == 0U) ? "BSS_OK" : "BSS_DIRTY");
	serial_puts(" AVX=");
	serial_putc(g_simd_caps.has_avx ? '1' : '0');
	serial_puts(" AVX2=");
	serial_putc(g_simd_caps.has_avx2 ? '1' : '0');
	serial_puts(" AVX512=");
	serial_putc(g_simd_caps.has_avx512f ? '1' : '0');
	serial_puts("\r\n");

	for (i = 0U; i < ZEVO_MAX_TICKS; i += 1U) {
		step_governor(&g_gov, &g_simd_caps);
	}

	serial_puts("KMAIN_64 HALT\r\n");
	for (;;) {
		__asm__ __volatile__ ("cli\n\thlt" : : : "memory");
	}
}
