/*
 * puptest's PowerUP task (a PPC ELF object, built with the MorphOS cross
 * compiler; ppc.library links its PPC* imports). PPCCreateTask starts it
 * with r3 = the 68k test's port, r4 = the results (16 longs, see
 * puptest.c). It talks to the 68k task through its own port, then checks
 * semaphores, timers and port lists, and returns: its start message is
 * replied to the 68k task.
 */
typedef unsigned long ULONG;
typedef long LONG;

ULONG PPCGetTaskAttr(ULONG tag);
void *PPCCreateMessage(void *replyPort, ULONG length);
void PPCDeleteMessage(void *msg);
ULONG PPCSendMessage(void *port, void *msg, void *data, ULONG length, ULONG id);
void *PPCWaitPort(void *port);
void *PPCGetMessage(void *port);
ULONG PPCGetMessageAttr(void *msg, ULONG attr);
ULONG PPCReplyMessage(void *msg);
void *PPCCreateSemaphore(ULONG *tags);
ULONG PPCDeleteSemaphore(void *sem);
void PPCObtainSemaphore(void *sem);
ULONG PPCAttemptSemaphore(void *sem);
void PPCReleaseSemaphore(void *sem);
void *PPCObtainSemaphoreByName(char *name);
void *PPCAttemptSemaphoreByName(char *name, ULONG *result);
void *PPCCreateTimerObject(ULONG *tags);
void PPCDeleteTimerObject(void *timer);
void PPCSetTimerObject(void *timer, ULONG tag, ULONG *value);
void PPCGetTimerObject(void *timer, ULONG tag, unsigned long long *value);
LONG PPCAllocSignal(LONG number);
void PPCFreeSignal(LONG number);
ULONG PPCWait(ULONG mask);
void PPCSignal(void *task, ULONG signals);
void *PPCFindTask(char *name);
void *PPCCreatePortList(void **ports, ULONG signals);
void PPCDeletePortList(void *list);
void *PPCWaitPortList(void *list);
ULONG PPCGetPortListAttr(void *list, ULONG attr);

#define PPCTASKTAG_MSGPORT	0x80020014
#define PPCTASKTAG_STARTUP_MSG	0x80020015
#define PPCTASKTAG_STARTUP_MSGDATA 0x80020016
#define PPCMSGTAG_DATA		0x80025000
#define PPCMSGTAG_MSGID		0x80025002
#define PPCMSGTAG_MSGTYPE	0x80025003
#define PPCSEMAPHORETAG_NAME	0x80025000
#define PPCTIMERTAG_CPU		0x80024001
#define PPCTIMERTAG_50HZ	0x80024002
#define PPCTIMERTAG_SIGNALMASK	0x80024003
#define PPCTIMERTAG_AUTOREMOVE	0x80024004
#define PPCTIMERTAG_START	0x80024011
#define PPCTIMERTAG_STOP	0x80024012
#define PPCTIMERTAG_TICKSPERSEC	0x80024013
#define PPCTIMERTAG_DIFFTICKS	0x80024015
#define PPCTIMERTAG_DIFFMICRO	0x80024016
#define PPCPORTLISTTAG_RECEIVEDSIGNALS 0x80026001
#define NT_MESSAGE 5
#define NT_REPLYMSG 7

int _start(void *port68k, ULONG *out) {
	void *port, *msg, *got, *sem, *timer, *list, *ports[2];
	ULONG tags[7], got68k = 0, replied = 0, n, result;
	unsigned long long v1 = 0, v2 = 0;
	char name[12];
	LONG sig;
	volatile ULONG spin;

	/* 0: the start message and its data */
	out[0] = PPCGetTaskAttr(PPCTASKTAG_STARTUP_MSG) != 0 && PPCGetTaskAttr(PPCTASKTAG_STARTUP_MSGDATA) == (ULONG) out;

	/* 1-3: its port; a message to the 68k port, the 68k's message here */
	port = (void *) PPCGetTaskAttr(PPCTASKTAG_MSGPORT);
	out[1] = port != 0;
	msg = PPCCreateMessage(port, 0);
	if (port && msg && PPCSendMessage(port68k, msg, port, 0, 1)) {
		for (n = 0; n < 1000 && !(got68k && replied); n++) {
			PPCWaitPort(port);
			while ((got = PPCGetMessage(port))) {
				if (got == msg && PPCGetMessageAttr(got, PPCMSGTAG_MSGTYPE) == NT_REPLYMSG) {
					replied = 1;
				} else if (PPCGetMessageAttr(got, PPCMSGTAG_MSGTYPE) == NT_MESSAGE &&
					   PPCGetMessageAttr(got, PPCMSGTAG_MSGID) == 2) {
					got68k = PPCGetMessageAttr(got, PPCMSGTAG_DATA) == 1234;
					PPCReplyMessage(got);
				}
			}
		}
	}
	out[2] = got68k;
	out[3] = replied;
	if (msg) PPCDeleteMessage(msg);

	/* 4-6: semaphores */
	name[0] = 'p'; name[1] = 'u'; name[2] = 'p'; name[3] = 's'; name[4] = 'e'; name[5] = 'm'; name[6] = 0;
	tags[0] = PPCSEMAPHORETAG_NAME; tags[1] = (ULONG) name; tags[2] = 0;
	sem = PPCCreateSemaphore(tags);
	out[4] = sem != 0;
	if (sem) {
		PPCObtainSemaphore(sem);
		out[5] = PPCAttemptSemaphore(sem) != 0;		/* nested, the owner */
		PPCReleaseSemaphore(sem);
		PPCReleaseSemaphore(sem);
		out[6] = PPCObtainSemaphoreByName(name) == sem &&
			 (PPCReleaseSemaphore(sem), PPCAttemptSemaphoreByName(name, &result) == sem) && result == 0;
		PPCReleaseSemaphore(sem);
		PPCDeleteSemaphore(sem);
	}

	/* 7-8: a CPU timer; 9: a 50 Hz job signals this task */
	tags[0] = PPCTIMERTAG_CPU; tags[1] = 1; tags[2] = 0;
	timer = PPCCreateTimerObject(tags);
	if (timer) {
		PPCSetTimerObject(timer, PPCTIMERTAG_START, 0);
		for (spin = 0; spin < 2000000; spin++)
			;
		PPCSetTimerObject(timer, PPCTIMERTAG_STOP, 0);
		PPCGetTimerObject(timer, PPCTIMERTAG_TICKSPERSEC, &v1);
		PPCGetTimerObject(timer, PPCTIMERTAG_DIFFTICKS, &v2);
		out[7] = v1 > 1000000 && v2 > 0;
		PPCGetTimerObject(timer, PPCTIMERTAG_DIFFMICRO, &v2);
		out[8] = v2 > 0 && v2 < 10000000;
		out[14] = (ULONG) v2;
		PPCDeleteTimerObject(timer);
	}
	sig = PPCAllocSignal(-1);
	if (sig >= 0) {
		tags[0] = PPCTIMERTAG_50HZ; tags[1] = 5;
		tags[2] = PPCTIMERTAG_SIGNALMASK; tags[3] = 1UL << sig;
		tags[4] = PPCTIMERTAG_AUTOREMOVE; tags[5] = 1; tags[6] = 0;
		timer = PPCCreateTimerObject(tags);
		if (timer) {
			PPCSetTimerObject(timer, PPCTIMERTAG_START, 0);
			out[9] = PPCWait(1UL << sig) == (1UL << sig);
			PPCDeleteTimerObject(timer);
		}
	}

	/* 10-11: a port list: an extended signal, then a message */
	if (port && sig >= 0) {
		ports[0] = port;
		ports[1] = 0;
		list = PPCCreatePortList(ports, 1UL << sig);
		if (list) {
			PPCSignal(PPCFindTask(0), 1UL << sig);
			out[10] = PPCWaitPortList(list) == 0 &&
				  PPCGetPortListAttr(list, PPCPORTLISTTAG_RECEIVEDSIGNALS) == (1UL << sig);
			msg = PPCCreateMessage(0, 0);
			if (msg) {
				PPCSendMessage(port, msg, 0, 0, 3);
				out[11] = PPCWaitPortList(list) == port && PPCGetMessage(port) == msg;
				PPCDeleteMessage(msg);
			}
			PPCDeletePortList(list);
		}
		PPCFreeSignal(sig);
	}
	out[15] = 1;	/* got to the end */
	return 0;
}
