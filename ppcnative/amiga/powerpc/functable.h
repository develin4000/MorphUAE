/*
 * powerpc.library (WarpOS) function table, in LVO order from -30.
 * The PPC-side functions (-300 to -888) are called by PPC code, which reads
 * the address from the JMP in the slot; the host fills those slots once it
 * runs PPC code (docs/ppc-native.md). Until then they return 0.
 * Names and offsets: SonnetAmiga common/sonnet_lib.fd (MIT).
 */
LIB_FUNC(wos_RunPPC) /* -30 */
LIB_FUNC(wos_WaitForPPC) /* -36 */
LIB_FUNC(wos_GetCPU) /* -42 */
LIB_FUNC(wos_PowerDebugMode) /* -48 */
LIB_FUNC(wos_AllocVec32) /* -54 */
LIB_FUNC(wos_FreeVec32) /* -60 */
LIB_FUNC(wos_SPrintF68K) /* -66 */
LIB_FUNC(wos_AllocXMsg) /* -72 */
LIB_FUNC(wos_FreeXMsg) /* -78 */
LIB_FUNC(wos_PutXMsg) /* -84 */
LIB_FUNC(wos_GetPPCState) /* -90 */
LIB_FUNC(wos_SetCache68K) /* -96 */
LIB_FUNC(wos_CreatePPCTask) /* -102 */
LIB_FUNC(wos_CausePPCInterrupt) /* -108 */
LIB_PAD /* -114 */
LIB_PAD /* -120 */
LIB_PAD /* -126 */
LIB_PAD /* -132 */
LIB_PAD /* -138 */
LIB_PAD /* -144 */
LIB_PAD /* -150 */
LIB_PAD /* -156 */
LIB_PAD /* -162 */
LIB_PAD /* -168 */
LIB_PAD /* -174 */
LIB_PAD /* -180 */
LIB_PAD /* -186 */
LIB_PAD /* -192 */
LIB_PAD /* -198 */
LIB_PAD /* -204 */
LIB_PAD /* -210 */
LIB_PAD /* -216 */
LIB_PAD /* -222 */
LIB_PAD /* -228 */
LIB_PAD /* -234 */
LIB_PAD /* -240 */
LIB_PAD /* -246 */
LIB_PAD /* -252 */
LIB_PAD /* -258 */
LIB_PAD /* -264 */
LIB_PAD /* -270 */
LIB_PAD /* -276 */
LIB_PAD /* -282 */
LIB_PAD /* -288 */
LIB_PAD /* -294 */
LIB_PAD /* -300 Run68K (PPC) */
LIB_PAD /* -306 WaitFor68K (PPC) */
LIB_PAD /* -312 SPrintF (PPC) */
LIB_PAD /* -318 Run68KLowLevel (PPC) */
LIB_PAD /* -324 AllocVecPPC (PPC) */
LIB_PAD /* -330 FreeVecPPC (PPC) */
LIB_PAD /* -336 CreateTaskPPC (PPC) */
LIB_PAD /* -342 DeleteTaskPPC (PPC) */
LIB_PAD /* -348 FindTaskPPC (PPC) */
LIB_PAD /* -354 InitSemaphorePPC (PPC) */
LIB_PAD /* -360 FreeSemaphorePPC (PPC) */
LIB_PAD /* -366 AddSemaphorePPC (PPC) */
LIB_PAD /* -372 RemSemaphorePPC (PPC) */
LIB_PAD /* -378 ObtainSemaphorePPC (PPC) */
LIB_PAD /* -384 AttemptSemaphorePPC (PPC) */
LIB_PAD /* -390 ReleaseSemaphorePPC (PPC) */
LIB_PAD /* -396 FindSemaphorePPC (PPC) */
LIB_PAD /* -402 InsertPPC (PPC) */
LIB_PAD /* -408 AddHeadPPC (PPC) */
LIB_PAD /* -414 AddTailPPC (PPC) */
LIB_PAD /* -420 RemovePPC (PPC) */
LIB_PAD /* -426 RemHeadPPC (PPC) */
LIB_PAD /* -432 RemTailPPC (PPC) */
LIB_PAD /* -438 EnqueuePPC (PPC) */
LIB_PAD /* -444 FindNamePPC (PPC) */
LIB_PAD /* -450 FindTagItemPPC (PPC) */
LIB_PAD /* -456 GetTagDataPPC (PPC) */
LIB_PAD /* -462 NextTagItemPPC (PPC) */
LIB_PAD /* -468 AllocSignalPPC (PPC) */
LIB_PAD /* -474 FreeSignalPPC (PPC) */
LIB_PAD /* -480 SetSignalPPC (PPC) */
LIB_PAD /* -486 SignalPPC (PPC) */
LIB_PAD /* -492 WaitPPC (PPC) */
LIB_PAD /* -498 SetTaskPriPPC (PPC) */
LIB_PAD /* -504 Signal68K (PPC) */
LIB_PAD /* -510 SetCache (PPC) */
LIB_PAD /* -516 SetExcHandler (PPC) */
LIB_PAD /* -522 RemExcHandler (PPC) */
LIB_PAD /* -528 Super (PPC) */
LIB_PAD /* -534 User (PPC) */
LIB_PAD /* -540 SetHardware (PPC) */
LIB_PAD /* -546 ModifyFPExc (PPC) */
LIB_PAD /* -552 WaitTime (PPC) */
LIB_PAD /* -558 ChangeStack (PPC) */
LIB_PAD /* -564 LockTaskList (PPC) */
LIB_PAD /* -570 UnLockTaskList (PPC) */
LIB_PAD /* -576 SetExcMMU (PPC) */
LIB_PAD /* -582 ClearExcMMU (PPC) */
LIB_PAD /* -588 ChangeMMU (PPC) */
LIB_PAD /* -594 GetInfo (PPC) */
LIB_PAD /* -600 CreateMsgPortPPC (PPC) */
LIB_PAD /* -606 DeleteMsgPortPPC (PPC) */
LIB_PAD /* -612 AddPortPPC (PPC) */
LIB_PAD /* -618 RemPortPPC (PPC) */
LIB_PAD /* -624 FindPortPPC (PPC) */
LIB_PAD /* -630 WaitPortPPC (PPC) */
LIB_PAD /* -636 PutMsgPPC (PPC) */
LIB_PAD /* -642 GetMsgPPC (PPC) */
LIB_PAD /* -648 ReplyMsgPPC (PPC) */
LIB_PAD /* -654 FreeAllMem (PPC) */
LIB_PAD /* -660 CopyMemPPC (PPC) */
LIB_PAD /* -666 AllocXMsgPPC (PPC) */
LIB_PAD /* -672 FreeXMsgPPC (PPC) */
LIB_PAD /* -678 PutXMsgPPC (PPC) */
LIB_PAD /* -684 GetSysTimePPC (PPC) */
LIB_PAD /* -690 AddTimePPC (PPC) */
LIB_PAD /* -696 SubTimePPC (PPC) */
LIB_PAD /* -702 CmpTimePPC (PPC) */
LIB_PAD /* -708 SetReplyPortPPC (PPC) */
LIB_PAD /* -714 SnoopTask (PPC) */
LIB_PAD /* -720 EndSnoopTask (PPC) */
LIB_PAD /* -726 GetHALInfo (PPC) */
LIB_PAD /* -732 SetScheduling (PPC) */
LIB_PAD /* -738 FindTaskByID (PPC) */
LIB_PAD /* -744 SetNiceValue (PPC) */
LIB_PAD /* -750 TrySemaphorePPC (PPC) */
LIB_PAD /* -756 AllocPrivateMem (PPC) */
LIB_PAD /* -762 FreePrivateMem (PPC) */
LIB_PAD /* -768 ResetPPC (PPC) */
LIB_PAD /* -774 NewListPPC (PPC) */
LIB_PAD /* -780 SetExceptPPC (PPC) */
LIB_PAD /* -786 ObtainSemaphoreSharedPPC (PPC) */
LIB_PAD /* -792 AttemptSemaphoreSharedPPC (PPC) */
LIB_PAD /* -798 ProcurePPC (PPC) */
LIB_PAD /* -804 VacatePPC (PPC) */
LIB_PAD /* -810 CauseInterrupt (PPC) */
LIB_PAD /* -816 CreatePoolPPC (PPC) */
LIB_PAD /* -822 DeletePoolPPC (PPC) */
LIB_PAD /* -828 AllocPooledPPC (PPC) */
LIB_PAD /* -834 FreePooledPPC (PPC) */
LIB_PAD /* -840 RawDoFmtPPC (PPC) */
LIB_PAD /* -846 PutPublicMsgPPC (PPC) */
LIB_PAD /* -852 AddUniquePortPPC (PPC) */
LIB_PAD /* -858 AddUniqueSemaphorePPC (PPC) */
LIB_PAD /* -864 IsExceptionMode (PPC) */
LIB_PAD /* -870 CreateMsgFramePPC (PPC) */
LIB_PAD /* -876 SendMsgFramePPC (PPC) */
LIB_PAD /* -882 FreeMsgFramePPC (PPC) */
LIB_PAD /* -888 StartSystem (PPC) */
