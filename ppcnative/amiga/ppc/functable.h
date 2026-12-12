/*
 * ppc.library (PowerUP) function table, in LVO order from -30, from the
 * MorphOS SDK's fd/ppc_lib.fd. Private entries return 0.
 */
LIB_FUNC(pup_PPCLoadObject) /* -30 */
LIB_FUNC(pup_PPCUnLoadObject) /* -36 */
LIB_FUNC(pup_PPCRunObject) /* -42 */
LIB_FUNC(pup_PPCAllocMem) /* -48 */
LIB_FUNC(pup_PPCFreeMem) /* -54 */
LIB_FUNC(pup_PPCAllocVec) /* -60 */
LIB_FUNC(pup_PPCFreeVec) /* -66 */
LIB_PAD /* -72 private1 */
LIB_PAD /* -78 private2 */
LIB_FUNC(pup_PPCCreateTask) /* -84 */
LIB_FUNC(pup_PPCDeleteTask) /* -90 */
LIB_FUNC(pup_PPCSignalTask) /* -96 */
LIB_FUNC(pup_PPCFindTask) /* -102 */
LIB_PAD /* -108 private3 */
LIB_FUNC(pup_PPCRunKernelObject) /* -114 */
LIB_PAD /* -120 private4 */
LIB_PAD /* -126 private5 */
LIB_FUNC(pup_PPCGetTaskAttrs) /* -132 */
LIB_FUNC(pup_PPCGetAttrs) /* -138 */
LIB_FUNC(pup_PPCFindTaskObject) /* -144 */
LIB_FUNC(pup_PPCRunKernelObjectFPU) /* -150 */
LIB_FUNC(pup_PPCReadLong) /* -156 */
LIB_FUNC(pup_PPCWriteLong) /* -162 */
LIB_PAD /* -168 private6 */
LIB_PAD /* -174 private7 */
LIB_FUNC(pup_PPCStartTask) /* -180 */
LIB_FUNC(pup_PPCStopTask) /* -186 */
LIB_FUNC(pup_PPCSetTaskAttrs) /* -192 */
LIB_FUNC(pup_PPCGetObjectAttrs) /* -198 */
LIB_FUNC(pup_PPCWriteLongFlush) /* -204 */
LIB_FUNC(pup_PPCReadWord) /* -210 */
LIB_FUNC(pup_PPCWriteWord) /* -216 */
LIB_FUNC(pup_PPCReadByte) /* -222 */
LIB_FUNC(pup_PPCWriteByte) /* -228 */
LIB_FUNC(pup_PPCCreatePool) /* -234 */
LIB_FUNC(pup_PPCDeletePool) /* -240 */
LIB_FUNC(pup_PPCAllocPooled) /* -246 */
LIB_FUNC(pup_PPCFreePooled) /* -252 */
LIB_FUNC(pup_PPCAllocVecPooled) /* -258 */
LIB_FUNC(pup_PPCFreeVecPooled) /* -264 */
LIB_FUNC(pup_PPCCreatePort) /* -270 */
LIB_FUNC(pup_PPCDeletePort) /* -276 */
LIB_FUNC(pup_PPCObtainPort) /* -282 */
LIB_FUNC(pup_PPCReleasePort) /* -288 */
LIB_FUNC(pup_PPCCreateMessage) /* -294 */
LIB_FUNC(pup_PPCDeleteMessage) /* -300 */
LIB_FUNC(pup_PPCGetMessageAttr) /* -306 */
LIB_FUNC(pup_PPCGetMessage) /* -312 */
LIB_PAD /* -318 private8 */
LIB_FUNC(pup_PPCReplyMessage) /* -324 */
LIB_FUNC(pup_PPCSendMessage) /* -330 */
LIB_FUNC(pup_PPCWaitPort) /* -336 */
LIB_FUNC(pup_PPCCacheClearE) /* -342 */
LIB_FUNC(pup_PPCCacheInvalidE) /* -348 */
LIB_PAD /* -354 private9 */
LIB_PAD /* -360 private10 */
LIB_FUNC(pup_PPCCreatePortList) /* -366 */
LIB_FUNC(pup_PPCDeletePortList) /* -372 */
LIB_FUNC(pup_PPCAddPortList) /* -378 */
LIB_FUNC(pup_PPCRemPortList) /* -384 */
LIB_FUNC(pup_PPCWaitPortList) /* -390 */
LIB_FUNC(pup_PPCGetPortListAttr) /* -396 */
LIB_FUNC(pup_PPCSetPortListAttr) /* -402 */
LIB_FUNC(pup_PPCLoadObjectTagList) /* -408 */
LIB_FUNC(pup_PPCSetAttrs) /* -414 */
LIB_PAD /* -420 private11 */
LIB_PAD /* -426 private12 */
LIB_FUNC(pup_PPCCacheTrashE) /* -432 */
LIB_FUNC(pup_PPCOpenLibrary) /* -438 */
LIB_FUNC(pup_PPCCloseLibrary) /* -444 */
LIB_FUNC(pup_PPCGetLibSymbol) /* -450 */
LIB_PAD /* -456 private13 */
