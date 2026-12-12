/*
 * wostest's PPC code (WarpOS): built with the MorphOS cross compiler into a
 * plain binary that wostest includes in its own code (amiga/Makefile).
 *
 * It must run wherever it is loaded, so: no global or static data, no
 * string constants or initialised arrays (the compiler would put them in
 * other sections and address them absolutely), only arguments and the
 * stack. The entry point must be the first function in the file.
 *
 * RunPPC calls it with d0 = PowerPCBase (r3), d1 = DOSBase (r4),
 * a0 = a string to print (r5), a1 = a results array (r6) and returns the
 * sum of 1 to 1000 in r3, so d0 after RunPPC.
 * With PPF_LINEAR, d2-d4 are r5-r7: d4 (crash) = 1 runs an illegal
 * instruction, for the crash monitor.
 */
typedef unsigned long ULONG;

struct PPCArgs {
	ULONG code, offset, flags, stack, stackSize;
	ULONG regs[15]; /* d0-d7, a0-a6 */
	double fregs[8];
};

/* A PPC-side function of powerpc.library: the address in its slot's JMP. */
#define WOS(base, lvo) (*(ULONG *) ((char *) (base) + (lvo) + 2))

typedef ULONG (*Func1)(void *base, ULONG a);
typedef ULONG (*Func2)(void *base, ULONG a, ULONG b);
typedef ULONG (*Func3)(void *base, ULONG a, ULONG b, ULONG c);

static inline __attribute__((always_inline)) void clear(struct PPCArgs *a) {
	volatile ULONG *p = (volatile ULONG *) a;
	ULONG i;
	for (i = 0; i < sizeof *a / 4; i++)
		p[i] = 0;
}

/* out[]: see wostest.c. */
ULONG wostest_ppc(void *PowerPCBase, void *DOSBase, char *text, ULONG *out, ULONG crash,
		ULONG self, ULONG signal) {
	struct PPCArgs args;
	ULONG i, sum = 0, tags[6], tv[2], values[1];
	volatile ULONG *mem;
	char fmt[12];

	if (crash == 1) {
		out[0] = 1;
		__asm__ volatile (".long 0" ::: "memory"); /* illegal: a program exception */
		out[0] = 2;
		return 0;
	}
	if (crash == 2 || crash == 3) {
		/* Like vbcc's WarpOS code: r2 = small data (here zeros), r13 a
		 * plain variable, for a few seconds, with Run68K calls between.
		 * crash 3 keeps r2 and r13 (for comparison). */
		ULONG zeros[64], sink = 0, round, save2, save13;
		for (i = 0; i < 64; i++)
			zeros[i] = 0;
		for (round = 0; round < 300; round++) {
			out[0] = round;
			if (crash == 2)
				__asm__ volatile ("mr %0,2\n\tmr %1,13\n\tmr 2,%2\n\tli 13,0\n\tmtctr %3\n"
					"1:\tstw 13,0(%4)\n\taddi 13,13,1\n\tbdnz 1b\n\tmr 2,%0\n\tmr 13,%1"
					: "=&r" (save2), "=&r" (save13)
					: "r" (zeros), "r" (4000000), "r" (&sink) : "ctr", "memory");
			else
				__asm__ volatile ("li %0,0\n\tmtctr %2\n"
					"1:\tstw %0,0(%3)\n\taddi %0,%0,1\n\tbdnz 1b"
					: "=&r" (save2), "=&r" (save13)
					: "r" (4000000), "r" (&sink) : "ctr", "memory");
			clear(&args);
			args.code = (ULONG) DOSBase;
			args.offset = (ULONG) -60;	/* Output() */
			args.regs[14] = (ULONG) DOSBase;
			((Func1) WOS(PowerPCBase, -300))(PowerPCBase, (ULONG) &args);
		}
		out[0] = round;
		return 0;
	}

	if (crash == 5) {
		/* the child of mode 6 (CreateTaskPPC): text = the parent's
		 * TaskPPC, self = its signal number */
		ULONG parent = (ULONG) text, me;
		out[2] = 1;
		clear(&args);
		args.code = (ULONG) DOSBase;
		args.offset = (ULONG) -60;	/* Output() through Run68K */
		args.regs[14] = (ULONG) DOSBase;
		((Func1) WOS(PowerPCBase, -300))(PowerPCBase, (ULONG) &args);
		out[3] = 1;
		me = ((Func1) WOS(PowerPCBase, -348))(PowerPCBase, 0);
		out[4] = me && me != parent;
		out[5] = 1;
		((Func2) WOS(PowerPCBase, -486))(PowerPCBase, parent, 1UL << self);
		((Func1) WOS(PowerPCBase, -342))(PowerPCBase, 0);	/* DeleteTaskPPC(NULL) */
		out[6] = 1;		/* not reached */
		return 0;
	}
	if (crash == 6) {
		/* CreateTaskPPC: a child running this code (self = its address)
		 * in mode 5; it signals back */
		ULONG sig, me, task, tags[20], name[4], got;
		for (i = 0; i < 16; i++)
			out[i] = 0;
		sig = ((Func1) WOS(PowerPCBase, -468))(PowerPCBase, (ULONG) -1);
		me = ((Func1) WOS(PowerPCBase, -348))(PowerPCBase, 0);
		name[0] = 0x776f7374;	/* "wostest child" */
		name[1] = 0x65737420;
		name[2] = 0x6368696c;
		name[3] = 0x64000000;
		tags[0] = 0x80100000; tags[1] = self;		/* TASKATTR_CODE */
		tags[2] = 0x80100002; tags[3] = (ULONG) name;	/* TASKATTR_NAME */
		tags[4] = 0x80100006; tags[5] = (ULONG) PowerPCBase;	/* r3 */
		tags[6] = 0x80100007; tags[7] = (ULONG) DOSBase;	/* r4 */
		tags[8] = 0x80100008; tags[9] = me;		/* r5: text = parent */
		tags[10] = 0x80100009; tags[11] = (ULONG) out;	/* r6 */
		tags[12] = 0x8010000a; tags[13] = 5;		/* r7: mode 5 */
		tags[14] = 0x8010000b; tags[15] = sig;		/* r8: its signal */
		tags[16] = 0;
		task = ((Func1) WOS(PowerPCBase, -336))(PowerPCBase, (ULONG) tags);
		out[0] = task != 0;
		if (task) {
			got = ((Func1) WOS(PowerPCBase, -492))(PowerPCBase, 1UL << sig);
			out[1] = got == (1UL << sig);
		}
		((Func1) WOS(PowerPCBase, -474))(PowerPCBase, sig);
		return 0;
	}
	if (crash == 4) {
		/* Step 3b: signals, semaphores, ports; out[i] = 1 for each
		 * passed check (see wostest.c, runSignals). */
		ULONG sem[14], sig, got, port, port2, msg[8], name[4];
		for (i = 0; i < 16; i++)
			out[i] = 0;
		/* Ctrl-C from the 68k side (set before the RunPPC) */
		out[0] = (((Func2) WOS(PowerPCBase, -480))(PowerPCBase, 0, 0x1000) & 0x1000) != 0;
		out[1] = (((Func2) WOS(PowerPCBase, -480))(PowerPCBase, 0, 0) & 0x1000) == 0;
		/* AllocSignalPPC, SignalPPC to itself, WaitPPC, FreeSignalPPC */
		sig = ((Func1) WOS(PowerPCBase, -468))(PowerPCBase, (ULONG) -1);
		out[2] = sig >= 16 && sig <= 31;
		if (out[2]) {
			ULONG self = ((Func1) WOS(PowerPCBase, -348))(PowerPCBase, 0);
			((Func2) WOS(PowerPCBase, -486))(PowerPCBase, self, 1UL << sig);
			out[3] = (((Func2) WOS(PowerPCBase, -480))(PowerPCBase, 0, 0) & (1UL << sig)) != 0;
			got = ((Func1) WOS(PowerPCBase, -492))(PowerPCBase, 1UL << sig);
			out[4] = got == (1UL << sig)
				&& !(((Func2) WOS(PowerPCBase, -480))(PowerPCBase, 0, 0) & (1UL << sig));
			((Func1) WOS(PowerPCBase, -474))(PowerPCBase, sig);
		}
		/* semaphores: nested obtain, attempt, release; public by name */
		for (i = 0; i < 14; i++)
			sem[i] = 0;
		name[0] = 0x776f7374;	/* "wostest.sem" */
		name[1] = 0x6573742e;
		name[2] = 0x73656d00;
		sem[2] = ((ULONG) name >> 16);	/* ln_Name at 10: sem[2] covers 8-11 */
		sem[3] = ((ULONG) name << 16);
		out[5] = ((Func1) WOS(PowerPCBase, -354))(PowerPCBase, (ULONG) sem) == (ULONG) -1;
		((Func1) WOS(PowerPCBase, -378))(PowerPCBase, (ULONG) sem);
		out[6] = ((Func1) WOS(PowerPCBase, -384))(PowerPCBase, (ULONG) sem) == (ULONG) -1
			&& sem[10] == ((Func1) WOS(PowerPCBase, -348))(PowerPCBase, 0);	/* ss_Owner at 40 */
		((Func1) WOS(PowerPCBase, -390))(PowerPCBase, (ULONG) sem);
		((Func1) WOS(PowerPCBase, -390))(PowerPCBase, (ULONG) sem);
		out[7] = sem[10] == 0;
		out[8] = ((Func1) WOS(PowerPCBase, -366))(PowerPCBase, (ULONG) sem) == (ULONG) -1
			&& ((Func1) WOS(PowerPCBase, -396))(PowerPCBase, (ULONG) name) == (ULONG) sem;
		((Func1) WOS(PowerPCBase, -372))(PowerPCBase, (ULONG) sem);
		out[9] = ((Func1) WOS(PowerPCBase, -396))(PowerPCBase, (ULONG) name) == 0;
		/* ports: put, wait, get; reply to a second port */
		port = ((Func1) WOS(PowerPCBase, -600))(PowerPCBase, 0);
		port2 = ((Func1) WOS(PowerPCBase, -600))(PowerPCBase, 0);
		out[10] = port && port2;
		if (port && port2) {
			for (i = 0; i < 8; i++)
				msg[i] = 0;
			msg[3] = port2 >> 16;			/* mn_ReplyPort at 14 */
			msg[4] = (port2 << 16) | 20;		/* and mn_Length at 18 */
			((Func2) WOS(PowerPCBase, -636))(PowerPCBase, port, (ULONG) msg);
			out[11] = ((Func1) WOS(PowerPCBase, -630))(PowerPCBase, port) == (ULONG) msg
				&& ((Func1) WOS(PowerPCBase, -642))(PowerPCBase, port) == (ULONG) msg
				&& ((Func1) WOS(PowerPCBase, -642))(PowerPCBase, port) == 0;
			((Func1) WOS(PowerPCBase, -648))(PowerPCBase, (ULONG) msg);
			out[12] = ((Func1) WOS(PowerPCBase, -630))(PowerPCBase, port2) == (ULONG) msg
				&& ((Func1) WOS(PowerPCBase, -642))(PowerPCBase, port2) == (ULONG) msg
				&& (msg[2] >> 24) == 7;		/* ln_Type NT_REPLYMSG */
			/* public port by name */
			*(volatile ULONG *) (port + 8) = (*(volatile ULONG *) (port + 8) & 0xffff0000) | ((ULONG) name >> 16);
			*(volatile ULONG *) (port + 12) = (*(volatile ULONG *) (port + 12) & 0x0000ffff) | ((ULONG) name << 16);
			((Func1) WOS(PowerPCBase, -612))(PowerPCBase, port);
			out[13] = ((Func1) WOS(PowerPCBase, -624))(PowerPCBase, (ULONG) name) == port;
			((Func1) WOS(PowerPCBase, -618))(PowerPCBase, port);
			out[14] = ((Func1) WOS(PowerPCBase, -624))(PowerPCBase, (ULONG) name) == 0;
		}
		if (port)
			((Func1) WOS(PowerPCBase, -606))(PowerPCBase, port);
		if (port2)
			((Func1) WOS(PowerPCBase, -606))(PowerPCBase, port2);
		return 0;
	}

	/* 1: native PPC code runs */
	for (i = 1; i <= 1000; i++)
		sum += i;
	out[0] = sum;

	/* 2: Run68K: dos.library PutStr(text) */
	clear(&args);
	args.code = (ULONG) DOSBase;
	args.offset = (ULONG) -948;
	args.regs[1] = (ULONG) text;
	args.regs[14] = (ULONG) DOSBase;
	out[1] = ((Func1) WOS(PowerPCBase, -300))(PowerPCBase, (ULONG) &args);
	out[2] = args.regs[0];

	/* 3: Run68K with a result: dos.library Output() */
	clear(&args);
	args.code = (ULONG) DOSBase;
	args.offset = (ULONG) -60;
	args.regs[14] = (ULONG) DOSBase;
	((Func1) WOS(PowerPCBase, -300))(PowerPCBase, (ULONG) &args);
	out[3] = args.regs[0];

	/* 4: AllocVecPPC(1000, MEMF_PUBLIC | MEMF_CLEAR, 0), FreeVecPPC */
	mem = (volatile ULONG *) ((Func3) WOS(PowerPCBase, -324))(PowerPCBase, 1000, 0x10001, 0);
	out[4] = (ULONG) mem;
	out[5] = 0;
	if (mem) {
		out[5] = mem[0] == 0 && mem[249] == 0;
		mem[0] = 0x12345678;
		mem[249] = 0x12345678;
		((Func1) WOS(PowerPCBase, -330))(PowerPCBase, (ULONG) mem);
	}

	/* 5: GetInfo(GETINFO_CPU, GETINFO_CPUCLOCK) */
	tags[0] = 0x80102000;
	tags[1] = 0;
	tags[2] = 0x80102007;
	tags[3] = 0;
	tags[4] = 0;
	((Func1) WOS(PowerPCBase, -594))(PowerPCBase, (ULONG) tags);
	out[6] = tags[1];
	out[7] = tags[3];

	/* 6: FindTaskPPC(NULL) */
	out[8] = ((Func1) WOS(PowerPCBase, -348))(PowerPCBase, 0);

	/* 7: GetSysTimePPC */
	tv[0] = tv[1] = 0;
	((Func1) WOS(PowerPCBase, -684))(PowerPCBase, (ULONG) tv);
	out[9] = tv[0];

	/* 8: SPrintF to the host log: "sum %ld" */
	fmt[0] = 's'; fmt[1] = 'u'; fmt[2] = 'm'; fmt[3] = ' ';
	fmt[4] = '%'; fmt[5] = 'l'; fmt[6] = 'd'; fmt[7] = 0;
	values[0] = sum;
	((Func2) WOS(PowerPCBase, -312))(PowerPCBase, (ULONG) fmt, (ULONG) values);

	/* 9: chip RAM (out[15]: a 16-long block from the 68k side), which only
	 * engine B reaches: sum it, and write the sum after it */
	if (out[15]) {
		volatile ULONG *chip = (volatile ULONG *) out[15];
		ULONG chipSum = 0;
		for (i = 0; i < 16; i++)
			chipSum += chip[i];
		out[10] = chipSum;
		chip[16] = chipSum ^ 0x5a5a5a5a;
	}

	return sum;
}
