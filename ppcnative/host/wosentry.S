/*
 * ppcnative.library: the jumps between the host (MorphOS, SysV ABI) and
 * WarpOS PPC code (PowerOpen-like ABI), used by wos.c.
 *
 * The two ABIs agree on r1 (stack), r3-r10 (arguments), r3 (result) and
 * on r14-r31, f14-f31, cr2-cr4 being kept by the callee. They differ on:
 * - r2: WarpOS code's TOC (small data, the 68k side's a4); MorphOS native
 *   code needs r2 = its task's EmulHandle for every system call.
 * - r13: WarpOS code keeps it (a second stack pointer); SysV code leaves it
 *   alone.
 * - the frame: a WarpOS callee saves LR at 8(r1), CR at 4(r1), r2 at 20(r1)
 *   of its caller's frame and may use the 32 bytes from 24(r1) for its
 *   arguments, so a frame calling WarpOS code needs 56 bytes or more.
 */

	.text

/*
 * ULONG ppcn_enter(struct wosRegs *regs, ULONG code, ULONG stack)
 *
 * Calls the WarpOS code at "code" on the stack "stack" (r1, already with
 * a frame) with r2-r12, r16-r31 and f1-f8 from regs (struct wosRegs:
 * gpr[32] at 0, fpr[] at 128, f1 at 136, hostSP at 200), r0 = 'WARP' as
 * WarpOS does, and puts r2-r12, r16-r31 and f1-f8 back into regs when it
 * returns; result 0.
 * r14 and r15 hold the host stack and regs on the way in; the way back
 * (ppcn_enter_ret) does not trust them: WarpOS code need not keep r14-r31
 * for its caller (PowerUp's main function returns with them changed, and
 * the old code then wrote the registers to its r15, dbplayer.library's
 * base, and took its r14 as the host stack). It finds regs as the mirror's
 * "active" (SysBase->ThisTask->tc_UserData->active) and the host stack in
 * it (regs->hostSP); offsets checked in wos.c.
 *
 * ppcn_enter_abort: where wos.c's monitor resumes a task whose PPC code
 * crashed, with r14 = regs->hostSP: back out of ppcn_enter with result 1.
 */
	.globl	ppcn_enter
	.type	ppcn_enter,@function
ppcn_enter:
	stwu	r1,-240(r1)
	mflr	r0
	stw	r0,244(r1)
	mfcr	r0
	stw	r0,8(r1)
	stw	r2,12(r1)
	stmw	r13,16(r1)
	stfd	f14,96(r1)
	stfd	f15,104(r1)
	stfd	f16,112(r1)
	stfd	f17,120(r1)
	stfd	f18,128(r1)
	stfd	f19,136(r1)
	stfd	f20,144(r1)
	stfd	f21,152(r1)
	stfd	f22,160(r1)
	stfd	f23,168(r1)
	stfd	f24,176(r1)
	stfd	f25,184(r1)
	stfd	f26,192(r1)
	stfd	f27,200(r1)
	stfd	f28,208(r1)
	stfd	f29,216(r1)
	stfd	f30,224(r1)
	stfd	f31,232(r1)

	mr	r14,r1
	mr	r15,r3
	stw	r1,200(r15)
	mtctr	r4
	mr	r1,r5
	lwz	r2,8(r15)
	lwz	r3,12(r15)
	lwz	r4,16(r15)
	lwz	r5,20(r15)
	lwz	r6,24(r15)
	lwz	r7,28(r15)
	lwz	r8,32(r15)
	lwz	r9,36(r15)
	lwz	r10,40(r15)
	lwz	r11,44(r15)
	lwz	r12,48(r15)
	lwz	r16,64(r15)
	lwz	r17,68(r15)
	lwz	r18,72(r15)
	lwz	r19,76(r15)
	lwz	r20,80(r15)
	lwz	r21,84(r15)
	lwz	r22,88(r15)
	lwz	r23,92(r15)
	lwz	r24,96(r15)
	lwz	r25,100(r15)
	lwz	r26,104(r15)
	lwz	r27,108(r15)
	lwz	r28,112(r15)
	lwz	r29,116(r15)
	lwz	r30,120(r15)
	lwz	r31,124(r15)
	lfd	f1,136(r15)
	lfd	f2,144(r15)
	lfd	f3,152(r15)
	lfd	f4,160(r15)
	lfd	f5,168(r15)
	lfd	f6,176(r15)
	lfd	f7,184(r15)
	lfd	f8,192(r15)
	lis	r0,0x5741	/* 'WARP' */
	ori	r0,r0,0x5250
	bctrl
	/* Engine B: the guest's LR, which the dispatcher knows as a host
	 * function (the way back out of the PPC code). */
	.globl	ppcn_enter_ret
ppcn_enter_ret:
	lis	r15,SysBase@ha
	lwz	r15,SysBase@l(r15)
	lwz	r15,276(r15)	/* ExecBase.ThisTask */
	lwz	r15,88(r15)	/* tc_UserData: the mirror */
	lwz	r15,4(r15)	/* mirror.active: regs */
	lwz	r14,200(r15)	/* regs->hostSP */

	stw	r2,8(r15)
	stw	r3,12(r15)
	stw	r4,16(r15)
	stw	r5,20(r15)
	stw	r6,24(r15)
	stw	r7,28(r15)
	stw	r8,32(r15)
	stw	r9,36(r15)
	stw	r10,40(r15)
	stw	r11,44(r15)
	stw	r12,48(r15)
	stw	r16,64(r15)
	stw	r17,68(r15)
	stw	r18,72(r15)
	stw	r19,76(r15)
	stw	r20,80(r15)
	stw	r21,84(r15)
	stw	r22,88(r15)
	stw	r23,92(r15)
	stw	r24,96(r15)
	stw	r25,100(r15)
	stw	r26,104(r15)
	stw	r27,108(r15)
	stw	r28,112(r15)
	stw	r29,116(r15)
	stw	r30,120(r15)
	stw	r31,124(r15)
	stfd	f1,136(r15)
	stfd	f2,144(r15)
	stfd	f3,152(r15)
	stfd	f4,160(r15)
	stfd	f5,168(r15)
	stfd	f6,176(r15)
	stfd	f7,184(r15)
	stfd	f8,192(r15)
	li	r3,0

ppcn_enter_out:
	mr	r1,r14
	lmw	r13,16(r1)
	lfd	f14,96(r1)
	lfd	f15,104(r1)
	lfd	f16,112(r1)
	lfd	f17,120(r1)
	lfd	f18,128(r1)
	lfd	f19,136(r1)
	lfd	f20,144(r1)
	lfd	f21,152(r1)
	lfd	f22,160(r1)
	lfd	f23,168(r1)
	lfd	f24,176(r1)
	lfd	f25,184(r1)
	lfd	f26,192(r1)
	lfd	f27,200(r1)
	lfd	f28,208(r1)
	lfd	f29,216(r1)
	lfd	f30,224(r1)
	lfd	f31,232(r1)
	lwz	r2,12(r1)
	lwz	r0,8(r1)
	mtcr	r0
	lwz	r0,244(r1)
	mtlr	r0
	addi	r1,r1,240
	blr
	.size	ppcn_enter,.-ppcn_enter

	.globl	ppcn_enter_abort
	.type	ppcn_enter_abort,@function
ppcn_enter_abort:
	li	r3,1
	b	ppcn_enter_out
	.size	ppcn_enter_abort,.-ppcn_enter_abort

/*
 * void ppcn_enter_exit(ULONG hostSP): from a host function the PPC code
 * called (DeleteTaskPPC of itself), back out of the ppcn_enter whose frame
 * is hostSP (regs->hostSP), which returns 2.
 */
	.globl	ppcn_enter_exit
	.type	ppcn_enter_exit,@function
ppcn_enter_exit:
	mr	r14,r3
	li	r3,2
	b	ppcn_enter_out
	.size	ppcn_enter_exit,.-ppcn_enter_exit

/*
 * The PPC-side functions of powerpc.library. WarpOS code calls them with
 *   lwz r0,LVO+2(r3) ; mtlr r0 ; blrl     (r3 = PowerPCBase)
 * so the library's jump table holds these addresses (WOS_PPCFUNC). Each
 * stub puts its index into r12 and goes to ppcn_wos_common, which saves the
 * caller's r2, sets r2 to this task's EmulHandle and calls
 *   ULONG ppcn_wos_dispatch(index, base, r4, r5, r6, r7, r8)   (wos.c)
 */
ppcn_wos_common:
	stwu	r1,-96(r1)
	mflr	r0
	stw	r0,100(r1)
	stw	r2,8(r1)
	stw	r3,12(r1)
	stw	r4,16(r1)
	stw	r5,20(r1)
	stw	r6,24(r1)
	stw	r7,28(r1)
	stw	r8,32(r1)
	stw	r12,36(r1)
	bl	ppcn_wos_emulhandle	/* needs no r2 */
	mr	r2,r3
	lwz	r3,36(r1)
	lwz	r4,12(r1)
	lwz	r5,16(r1)
	lwz	r6,20(r1)
	lwz	r7,24(r1)
	lwz	r8,28(r1)
	lwz	r9,32(r1)
	bl	ppcn_wos_dispatch
	lwz	r2,8(r1)
	lwz	r0,100(r1)
	mtlr	r0
	addi	r1,r1,96
	blr

ppcn_wos_stub0:
	li	r12,0
	b	ppcn_wos_common
ppcn_wos_stub1:
	li	r12,1
	b	ppcn_wos_common
ppcn_wos_stub2:
	li	r12,2
	b	ppcn_wos_common
ppcn_wos_stub3:
	li	r12,3
	b	ppcn_wos_common
ppcn_wos_stub4:
	li	r12,4
	b	ppcn_wos_common
ppcn_wos_stub5:
	li	r12,5
	b	ppcn_wos_common
ppcn_wos_stub6:
	li	r12,6
	b	ppcn_wos_common
ppcn_wos_stub7:
	li	r12,7
	b	ppcn_wos_common
ppcn_wos_stub8:
	li	r12,8
	b	ppcn_wos_common
ppcn_wos_stub9:
	li	r12,9
	b	ppcn_wos_common
ppcn_wos_stub10:
	li	r12,10
	b	ppcn_wos_common
ppcn_wos_stub11:
	li	r12,11
	b	ppcn_wos_common
ppcn_wos_stub12:
	li	r12,12
	b	ppcn_wos_common
ppcn_wos_stub13:
	li	r12,13
	b	ppcn_wos_common
ppcn_wos_stub14:
	li	r12,14
	b	ppcn_wos_common
ppcn_wos_stub15:
	li	r12,15
	b	ppcn_wos_common
ppcn_wos_stub16:
	li	r12,16
	b	ppcn_wos_common
ppcn_wos_stub17:
	li	r12,17
	b	ppcn_wos_common
ppcn_wos_stub18:
	li	r12,18
	b	ppcn_wos_common
ppcn_wos_stub19:
	li	r12,19
	b	ppcn_wos_common
ppcn_wos_stub20:
	li	r12,20
	b	ppcn_wos_common
ppcn_wos_stub21:
	li	r12,21
	b	ppcn_wos_common
ppcn_wos_stub22:
	li	r12,22
	b	ppcn_wos_common
ppcn_wos_stub23:
	li	r12,23
	b	ppcn_wos_common
ppcn_wos_stub24:
	li	r12,24
	b	ppcn_wos_common
ppcn_wos_stub25:
	li	r12,25
	b	ppcn_wos_common
ppcn_wos_stub26:
	li	r12,26
	b	ppcn_wos_common
ppcn_wos_stub27:
	li	r12,27
	b	ppcn_wos_common
ppcn_wos_stub28:
	li	r12,28
	b	ppcn_wos_common
ppcn_wos_stub29:
	li	r12,29
	b	ppcn_wos_common
ppcn_wos_stub30:
	li	r12,30
	b	ppcn_wos_common
ppcn_wos_stub31:
	li	r12,31
	b	ppcn_wos_common
ppcn_wos_stub32:
	li	r12,32
	b	ppcn_wos_common
ppcn_wos_stub33:
	li	r12,33
	b	ppcn_wos_common
ppcn_wos_stub34:
	li	r12,34
	b	ppcn_wos_common
ppcn_wos_stub35:
	li	r12,35
	b	ppcn_wos_common
ppcn_wos_stub36:
	li	r12,36
	b	ppcn_wos_common
ppcn_wos_stub37:
	li	r12,37
	b	ppcn_wos_common
ppcn_wos_stub38:
	li	r12,38
	b	ppcn_wos_common
ppcn_wos_stub39:
	li	r12,39
	b	ppcn_wos_common
ppcn_wos_stub40:
	li	r12,40
	b	ppcn_wos_common
ppcn_wos_stub41:
	li	r12,41
	b	ppcn_wos_common
ppcn_wos_stub42:
	li	r12,42
	b	ppcn_wos_common
ppcn_wos_stub43:
	li	r12,43
	b	ppcn_wos_common
ppcn_wos_stub44:
	li	r12,44
	b	ppcn_wos_common
ppcn_wos_stub45:
	li	r12,45
	b	ppcn_wos_common
ppcn_wos_stub46:
	li	r12,46
	b	ppcn_wos_common
ppcn_wos_stub47:
	li	r12,47
	b	ppcn_wos_common
ppcn_wos_stub48:
	li	r12,48
	b	ppcn_wos_common
ppcn_wos_stub49:
	li	r12,49
	b	ppcn_wos_common
ppcn_wos_stub50:
	li	r12,50
	b	ppcn_wos_common
ppcn_wos_stub51:
	li	r12,51
	b	ppcn_wos_common
ppcn_wos_stub52:
	li	r12,52
	b	ppcn_wos_common
ppcn_wos_stub53:
	li	r12,53
	b	ppcn_wos_common
ppcn_wos_stub54:
	li	r12,54
	b	ppcn_wos_common
ppcn_wos_stub55:
	li	r12,55
	b	ppcn_wos_common
ppcn_wos_stub56:
	li	r12,56
	b	ppcn_wos_common
ppcn_wos_stub57:
	li	r12,57
	b	ppcn_wos_common
ppcn_wos_stub58:
	li	r12,58
	b	ppcn_wos_common
ppcn_wos_stub59:
	li	r12,59
	b	ppcn_wos_common
ppcn_wos_stub60:
	li	r12,60
	b	ppcn_wos_common
ppcn_wos_stub61:
	li	r12,61
	b	ppcn_wos_common
ppcn_wos_stub62:
	li	r12,62
	b	ppcn_wos_common
ppcn_wos_stub63:
	li	r12,63
	b	ppcn_wos_common
ppcn_wos_stub64:
	li	r12,64
	b	ppcn_wos_common
ppcn_wos_stub65:
	li	r12,65
	b	ppcn_wos_common
ppcn_wos_stub66:
	li	r12,66
	b	ppcn_wos_common
ppcn_wos_stub67:
	li	r12,67
	b	ppcn_wos_common
ppcn_wos_stub68:
	li	r12,68
	b	ppcn_wos_common
ppcn_wos_stub69:
	li	r12,69
	b	ppcn_wos_common
ppcn_wos_stub70:
	li	r12,70
	b	ppcn_wos_common
ppcn_wos_stub71:
	li	r12,71
	b	ppcn_wos_common
ppcn_wos_stub72:
	li	r12,72
	b	ppcn_wos_common
ppcn_wos_stub73:
	li	r12,73
	b	ppcn_wos_common
ppcn_wos_stub74:
	li	r12,74
	b	ppcn_wos_common
ppcn_wos_stub75:
	li	r12,75
	b	ppcn_wos_common
ppcn_wos_stub76:
	li	r12,76
	b	ppcn_wos_common
ppcn_wos_stub77:
	li	r12,77
	b	ppcn_wos_common
ppcn_wos_stub78:
	li	r12,78
	b	ppcn_wos_common
ppcn_wos_stub79:
	li	r12,79
	b	ppcn_wos_common
ppcn_wos_stub80:
	li	r12,80
	b	ppcn_wos_common
ppcn_wos_stub81:
	li	r12,81
	b	ppcn_wos_common
ppcn_wos_stub82:
	li	r12,82
	b	ppcn_wos_common
ppcn_wos_stub83:
	li	r12,83
	b	ppcn_wos_common
ppcn_wos_stub84:
	li	r12,84
	b	ppcn_wos_common
ppcn_wos_stub85:
	li	r12,85
	b	ppcn_wos_common
ppcn_wos_stub86:
	li	r12,86
	b	ppcn_wos_common
ppcn_wos_stub87:
	li	r12,87
	b	ppcn_wos_common
ppcn_wos_stub88:
	li	r12,88
	b	ppcn_wos_common
ppcn_wos_stub89:
	li	r12,89
	b	ppcn_wos_common
ppcn_wos_stub90:
	li	r12,90
	b	ppcn_wos_common
ppcn_wos_stub91:
	li	r12,91
	b	ppcn_wos_common
ppcn_wos_stub92:
	li	r12,92
	b	ppcn_wos_common
ppcn_wos_stub93:
	li	r12,93
	b	ppcn_wos_common
ppcn_wos_stub94:
	li	r12,94
	b	ppcn_wos_common
ppcn_wos_stub95:
	li	r12,95
	b	ppcn_wos_common
ppcn_wos_stub96:
	li	r12,96
	b	ppcn_wos_common
ppcn_wos_stub97:
	li	r12,97
	b	ppcn_wos_common
ppcn_wos_stub98:
	li	r12,98
	b	ppcn_wos_common

/*
 * The PPC-side functions of ppc.library (PowerUP, SysV ABI). The ELF loader
 * (pup.c) points every function an object imports at a trampoline in the
 * object that jumps (bctr) to one of these stubs; stub i is
 * ppcn_pup_stubs_start + 8 * i. ppcn_pup_common calls
 *   unsigned long long ppcn_pup_dispatch(struct pupCall *)   (pup.c)
 * with the frame below and returns its result in r3:r4 and f1:
 *   16 index, 20-51 r3-r10, 52 r11 (the trampoline's import name),
 *   56 the caller's r1 (stack arguments from 8 on), 64 f1, 72 f2, 80 f1 out
 */
ppcn_pup_common:
	stwu	r1,-96(r1)
	mflr	r0
	stw	r0,100(r1)
	stw	r2,8(r1)
	stw	r12,16(r1)
	stw	r3,20(r1)
	stw	r4,24(r1)
	stw	r5,28(r1)
	stw	r6,32(r1)
	stw	r7,36(r1)
	stw	r8,40(r1)
	stw	r9,44(r1)
	stw	r10,48(r1)
	stw	r11,52(r1)
	addi	r0,r1,96
	stw	r0,56(r1)
	stfd	f1,64(r1)
	stfd	f2,72(r1)
	stfd	f1,80(r1)
	bl	ppcn_wos_emulhandle	/* needs no r2 */
	mr	r2,r3
	addi	r3,r1,16
	bl	ppcn_pup_dispatch
	lfd	f1,80(r1)
	lwz	r2,8(r1)
	lwz	r0,100(r1)
	mtlr	r0
	addi	r1,r1,96
	blr

#include "pupfuncs.h"
	.globl	ppcn_pup_stubs_start
ppcn_pup_stubs_start:
	.set	pupIndex,0
	.rept	PPCN_PUP_FUNCS
	li	r12,pupIndex
	b	ppcn_pup_common
	.set	pupIndex,pupIndex+1
	.endr

	.section .rodata
	.align	2
	.globl	ppcn_wos_stubs
ppcn_wos_stubs:
	.long	ppcn_wos_stub0
	.long	ppcn_wos_stub1
	.long	ppcn_wos_stub2
	.long	ppcn_wos_stub3
	.long	ppcn_wos_stub4
	.long	ppcn_wos_stub5
	.long	ppcn_wos_stub6
	.long	ppcn_wos_stub7
	.long	ppcn_wos_stub8
	.long	ppcn_wos_stub9
	.long	ppcn_wos_stub10
	.long	ppcn_wos_stub11
	.long	ppcn_wos_stub12
	.long	ppcn_wos_stub13
	.long	ppcn_wos_stub14
	.long	ppcn_wos_stub15
	.long	ppcn_wos_stub16
	.long	ppcn_wos_stub17
	.long	ppcn_wos_stub18
	.long	ppcn_wos_stub19
	.long	ppcn_wos_stub20
	.long	ppcn_wos_stub21
	.long	ppcn_wos_stub22
	.long	ppcn_wos_stub23
	.long	ppcn_wos_stub24
	.long	ppcn_wos_stub25
	.long	ppcn_wos_stub26
	.long	ppcn_wos_stub27
	.long	ppcn_wos_stub28
	.long	ppcn_wos_stub29
	.long	ppcn_wos_stub30
	.long	ppcn_wos_stub31
	.long	ppcn_wos_stub32
	.long	ppcn_wos_stub33
	.long	ppcn_wos_stub34
	.long	ppcn_wos_stub35
	.long	ppcn_wos_stub36
	.long	ppcn_wos_stub37
	.long	ppcn_wos_stub38
	.long	ppcn_wos_stub39
	.long	ppcn_wos_stub40
	.long	ppcn_wos_stub41
	.long	ppcn_wos_stub42
	.long	ppcn_wos_stub43
	.long	ppcn_wos_stub44
	.long	ppcn_wos_stub45
	.long	ppcn_wos_stub46
	.long	ppcn_wos_stub47
	.long	ppcn_wos_stub48
	.long	ppcn_wos_stub49
	.long	ppcn_wos_stub50
	.long	ppcn_wos_stub51
	.long	ppcn_wos_stub52
	.long	ppcn_wos_stub53
	.long	ppcn_wos_stub54
	.long	ppcn_wos_stub55
	.long	ppcn_wos_stub56
	.long	ppcn_wos_stub57
	.long	ppcn_wos_stub58
	.long	ppcn_wos_stub59
	.long	ppcn_wos_stub60
	.long	ppcn_wos_stub61
	.long	ppcn_wos_stub62
	.long	ppcn_wos_stub63
	.long	ppcn_wos_stub64
	.long	ppcn_wos_stub65
	.long	ppcn_wos_stub66
	.long	ppcn_wos_stub67
	.long	ppcn_wos_stub68
	.long	ppcn_wos_stub69
	.long	ppcn_wos_stub70
	.long	ppcn_wos_stub71
	.long	ppcn_wos_stub72
	.long	ppcn_wos_stub73
	.long	ppcn_wos_stub74
	.long	ppcn_wos_stub75
	.long	ppcn_wos_stub76
	.long	ppcn_wos_stub77
	.long	ppcn_wos_stub78
	.long	ppcn_wos_stub79
	.long	ppcn_wos_stub80
	.long	ppcn_wos_stub81
	.long	ppcn_wos_stub82
	.long	ppcn_wos_stub83
	.long	ppcn_wos_stub84
	.long	ppcn_wos_stub85
	.long	ppcn_wos_stub86
	.long	ppcn_wos_stub87
	.long	ppcn_wos_stub88
	.long	ppcn_wos_stub89
	.long	ppcn_wos_stub90
	.long	ppcn_wos_stub91
	.long	ppcn_wos_stub92
	.long	ppcn_wos_stub93
	.long	ppcn_wos_stub94
	.long	ppcn_wos_stub95
	.long	ppcn_wos_stub96
	.long	ppcn_wos_stub97
	.long	ppcn_wos_stub98
