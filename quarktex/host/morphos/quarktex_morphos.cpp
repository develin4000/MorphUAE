// QuarkTex NG host library for MorphUAE on MorphOS: the qt_* functions the
// 68k libraries call through uaenative.library, as host/quarktex.cpp has
// them for WinUAE on Windows, with the same protocol.
//
// Every context draws with TinyGL into a 3D bitmap of its own (as MorphUAE's
// TinyGL display does). At each swap the bitmap is read back and written
// into the Amiga bitmap the 68k side names (host/present.h), where MorphUAE
// shows it like any other RTG graphics, in a window or fullscreen. So only
// offscreen contexts exist: the 68k libraries make those on 15-, 16- and
// 32-bit RTG screens; on planar and 8-bit screens, where they would ask for
// a host window over the emulator's, creating the context fails.
//
// Warp3D.library's contexts (QT_CONTEXT_CORE) draw through host/w3d.cpp and
// ffp_tinygl.cpp; agl.library's (OpenGL 1.1) pass their calls straight on
// to TinyGL (host/gldecode.cpp); ogles2.library's (also QT_CONTEXT_CORE)
// go through host/ogles2.cpp to TinyGL's OpenGL 2.1; minigl.library's
// (QT_CONTEXT_PLAIN) pass their OpenGL calls on as agl's do, and their
// vertex arrays and multitexture go through host/mgl.cpp. ogles3.library's
// (QT_CONTEXT_ES3) are refused: OpenGL ES 3 needs OpenGL 3 and later, which
// TinyGL does not have.
#include <exec/types.h>
#include <graphics/gfx.h>
#include <graphics/rastport.h>
#include <intuition/screens.h>
#include <cybergraphx/cybergraphics.h>
#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
#include <proto/cybergraphics.h>
#include <dos/dos.h>
#include <dos/dostags.h>
#include <exec/tasks.h>
#include <proto/dos.h>
#include <proto/tinygl.h>
#include <tgl/gl.h>
#include <tgl/gla.h>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "../uni.h"
#include "uni_morphos.h"
#include "../gldecode.h"
#include "../present.h"
#include "ffp_tinygl.h"
#include "runtime.h"

#ifndef BMF_3DTARGET
#define BMF_3DTARGET (1UL << 12)
#endif

// Must match QT_PROTOCOL_VERSION in gl/gl.c.
#define QT_PROTOCOL_VERSION 12

#define UNI_ERROR_INIT_FAILED 0x70000009

struct Library* TinyGLBase = 0;
struct GfxBase* GfxBase = 0;
struct IntuitionBase* IntuitionBase = 0;
struct Library* CyberGfxBase = 0;

extern "C" {
	uni_resolve_function uni_resolve = 0;
	// MorphUAE's addition to UNI (uni_morphos.h): tells it which Amiga
	// memory we wrote, so that its RTG display redraws those lines.
	void (*uni_memory_written)(uint32_t address, uint32_t size) = 0;
	// And (MorphUAE 2026-12-09): shows a context's 3D bitmap over the RTG
	// screen itself, so the frame need not be read back (qt_swap_buffers).
	unsigned long (*uni_rtg_overlay)(struct UniRtgOverlay* overlay) = 0;
	// The context TinyGL's glXxx macros draw with (host/gldecode.cpp).
	GLContext* __tglContext = 0;
}

namespace {
	// qt_create_context flags, as in gl/gl.h.
	const int32_t contextCore = 1;
	const int32_t contextPlain = 2;
	const int32_t contextOffscreen = 4;
	const int32_t contextHostOrder = 8;
	const int32_t contextEs3 = 16;

	struct Context {
		uint32_t id;
		GLContext* gl;
		struct BitMap* bitmap;
		int bitmapWidth, bitmapHeight; // the bitmap may be larger than the picture
		int width, height;              // the picture, at the bitmap's bottom left
		ffp::Context* ffp;              // Warp3D only; 0 for agl
		uint8_t* pixels;                // the picture read back, top down
		ULONG loggedFormat;             // pixel format last logged, +1
		int glState;                    // glReadPixels read back: 0 not checked yet, 1 used, 2 not
		bool overlaid;                  // MorphUAE shows the frames itself (uni_rtg_overlay)
		unsigned long overlayAnswer;    // its last answer, logged when it changes (+1)
		// What MorphUAE shows: the last whole frame for each Amiga bitmap
		// (a double or triple buffered screen's buffers).
		struct Front {
			uint32_t address;
			struct BitMap* bitmap;
			int width, height;
			unsigned long used;     // c->swaps when last written
			unsigned long frames;   // frames given for it: picks the strip (swap)
		} front[3];
		size_t pixelsSize;
		unsigned long swaps;
		// Read back in the background (the worker task, below): two
		// snapshots of the frame; the worker reads one (reading) while the
		// newest frame waits in the other (queued), with where it goes.
		struct BitMap* snap[2];
		int snapWidth, snapHeight;
		int reading, queued;            // snapshot index, -1 for none
		present::Target queuedTarget;
		// The worker reads a snapshot into work, then swaps work and ready:
		// ready is the newest frame read back (top down, ARGB), written into
		// Amiga memory by the emulator's task at the next swap.
		uint8_t* work;
		uint8_t* ready;
		bool readyValid;                // ready holds a frame
		bool readyFresh;                // not written anywhere yet
		present::Target readyTarget;    // where its own frame went
		bool selfWritten;               // the worker wrote it itself (the
		present::Target selfTarget;     // program stopped drawing): reported
	};

	// No std::map: the library has no startup code to construct globals.
	const int maxContexts = 64;
	Context* contexts[maxContexts];
	uint32_t nextId = 1;
	Context* active = 0;
	bool opened = false;

	void log(const char* line) {
		qt_log_line(line);
	}

	// --- Read back in the background -------------------------------------
	// Where MorphUAE cannot show a frame itself (the overlay and TinyGL
	// renderers), the frame is read back from video memory and written into
	// Amiga memory: 190 ms for 640x480. In the emulator's task that stopped
	// the emulation, its sound too (music breaking up, 2026-12-09). So a
	// task of the emulator's priority does it, sharing the CPU with it: the
	// emulation goes on, the picture follows when there is time for it.
	// Only the reading back (video memory to main memory, the slow part)
	// is done there: the frame read is written into Amiga memory (3 ms) by
	// the emulator's task at the next swap, at the moment the frame would
	// have been written before (a window's frame at the program's
	// ClipBlit), so that it never covers what the program draws after it
	// (The Vague #1 windowed flickered when the worker wrote frames). The
	// picture is a frame or two behind. When the program stops swapping
	// (a still picture), the worker writes the last frame itself.
	struct SignalSemaphore jobsLock;    // the contexts' snapshot fields
	bool jobsLockReady = false;
	struct Task* volatile worker = 0;
	struct Task* workerParent = 0;
	volatile ULONG workerSignal = 0;
	volatile bool workerQuit = false;
	volatile unsigned long queuedCount = 0; // frames queued so far
	volatile unsigned long asyncFrames = 0, asyncDropped = 0;
	volatile unsigned long long asyncTicks = 0;
	unsigned long long timeBase();

	// Reports rows top..bottom - 1 of the target as written.
	void reportRows(const present::Target& t, int height) {
		int32_t top = t.top > 0 ? t.top : 0;
		int32_t bottom = t.top + (t.height < height ? t.height : height);
		if (bottom > static_cast<int32_t>(t.bitmapHeight)) bottom = static_cast<int32_t>(t.bitmapHeight);
		if (bottom > top && uni_memory_written)
			uni_memory_written(t.address + static_cast<uint32_t>(top) * t.bytesPerRow,
				static_cast<uint32_t>(bottom - top) * t.bytesPerRow);
	}

	// Whether a context has a frame read back that nobody wrote yet (with
	// jobsLock).
	bool anyFresh() {
		for (int i = 0; i < maxContexts; ++i)
			if (contexts[i] && contexts[i]->readyFresh) return true;
		return false;
	}

	void workerMain() {
		BYTE bit = AllocSignal(-1);
		workerSignal = bit >= 0 ? 1UL << bit : 0;
		Signal(workerParent, SIGF_SINGLE);
		if (bit < 0) {
			worker = 0;
			return;
		}
		int next = 0, quiet = 0;
		unsigned long seen = queuedCount;
		while (!workerQuit) {
			ObtainSemaphore(&jobsLock);
			bool fresh = anyFresh();
			ReleaseSemaphore(&jobsLock);
			// Frames waiting to be written: look again in 40 ms (for the
			// still picture); else sleep until a frame is queued.
			if (fresh) Delay(2);
			else Wait(workerSignal | SIGBREAKF_CTRL_C);
			for (;;) {
				// A queued frame, contexts taken in turn.
				ObtainSemaphore(&jobsLock);
				Context* c = 0;
				for (int n = 0; n < maxContexts && !c; ++n) {
					Context* k = contexts[(next + n) % maxContexts];
					if (k && k->queued >= 0) {
						c = k;
						next = (next + n + 1) % maxContexts;
					}
				}
				if (!c || workerQuit) {
					ReleaseSemaphore(&jobsLock);
					break;
				}
				c->reading = c->queued;
				c->queued = -1;
				present::Target t = c->queuedTarget;
				struct BitMap* bm = c->snap[c->reading];
				int w = c->snapWidth, h = c->snapHeight;
				uint8_t* into = c->work;
				ReleaseSemaphore(&jobsLock);

				unsigned long long t0 = timeBase();
				struct RastPort rp;
				InitRastPort(&rp);
				rp.BitMap = bm;
				ReadPixelArray(into, 0, 0, w * 4, &rp, 0, 0, w, h, RECTFMT_ARGB);
				asyncTicks += timeBase() - t0;
				asyncFrames++;

				ObtainSemaphore(&jobsLock);
				c->work = c->ready;
				c->ready = into;
				c->readyValid = true;
				c->readyFresh = true;
				c->readyTarget = t;
				c->reading = -1;
				ReleaseSemaphore(&jobsLock);
			}
			// No frame queued for 200 ms: the program shows a still picture
			// (or waits); its last frame is written from here.
			if (queuedCount != seen) {
				seen = queuedCount;
				quiet = 0;
			}
			else if (++quiet >= 5) {
				quiet = 0;
				ObtainSemaphore(&jobsLock);
				for (int i = 0; i < maxContexts; ++i) {
					Context* c = contexts[i];
					if (!c || !c->readyFresh || c->queued >= 0) continue;
					c->readyFresh = false;
					if (present::write(c->ready, c->snapWidth, c->snapHeight, c->readyTarget, uni_resolve, true, present::ARGB)) {
						reportRows(c->readyTarget, c->snapHeight);
						c->selfWritten = true;
						c->selfTarget = c->readyTarget;
					}
				}
				ReleaseSemaphore(&jobsLock);
			}
		}
		Forbid();
		worker = 0;
		FreeSignal(bit);
	}

	bool startWorker() {
		if (worker) return true;
		if (!DOSBase) return false;
		if (!jobsLockReady) {
			InitSemaphore(&jobsLock);
			jobsLockReady = true;
		}
		workerQuit = false;
		workerParent = FindTask(0);
		SetSignal(0, SIGF_SINGLE);
		struct Process* p = CreateNewProcTags(NP_Entry, reinterpret_cast<ULONG>(&workerMain),
			NP_CodeType, CODETYPE_PPC, NP_Name, reinterpret_cast<ULONG>("QuarkTex NG read back"),
			NP_Priority, static_cast<ULONG>(static_cast<LONG>(workerParent->tc_Node.ln_Pri)), TAG_DONE);
		if (!p) {
			log("Warning: no task for reading frames back in the background; read back in the emulator's");
			return false;
		}
		worker = &p->pr_Task;
		Wait(SIGF_SINGLE);
		if (!workerSignal) {
			while (worker) Delay(1);
			return false;
		}
		log("frames that MorphUAE cannot show itself are read back in the background and written at the next frame");
		return true;
	}

	void stopWorker() {
		if (!worker) return;
		workerQuit = true;
		Signal(worker, SIGBREAKF_CTRL_C);
		while (worker) Delay(1);
	}

	// Takes the context's frames out of the worker's hands (before its
	// snapshots or the context go).
	void dropJobs(Context* c) {
		if (!jobsLockReady) return;
		ObtainSemaphore(&jobsLock);
		c->queued = -1;
		while (c->reading >= 0) {
			ReleaseSemaphore(&jobsLock);
			Delay(1);
			ObtainSemaphore(&jobsLock);
		}
		ReleaseSemaphore(&jobsLock);
	}

	void freeSnaps(Context* c) {
		dropJobs(c);
		for (int i = 0; i < 2; ++i) {
			if (c->snap[i]) FreeBitMap(c->snap[i]);
			c->snap[i] = 0;
		}
		if (jobsLockReady) ObtainSemaphore(&jobsLock);
		free(c->work);
		free(c->ready);
		c->work = c->ready = 0;
		c->readyValid = c->readyFresh = false;
		c->snapWidth = c->snapHeight = 0;
		if (jobsLockReady) ReleaseSemaphore(&jobsLock);
	}

	// Queues the frame (the 3D bitmap's picture, width x height) for the
	// worker: copied (in video memory) into the snapshot it is not reading.
	bool queueFrame(Context* c, const present::Target& t, int width, int height) {
		if (!startWorker()) return false;
		ObtainSemaphore(&jobsLock);
		if (c->snapWidth != width || c->snapHeight != height || !c->work) {
			ReleaseSemaphore(&jobsLock);
			freeSnaps(c);
			size_t bytes = static_cast<size_t>(width) * height * 4;
			uint8_t* work = static_cast<uint8_t*>(malloc(bytes));
			uint8_t* ready = static_cast<uint8_t*>(malloc(bytes));
			ObtainSemaphore(&jobsLock);
			c->work = work;
			c->ready = ready;
			if (!work || !ready) {
				free(work);
				free(ready);
				c->work = c->ready = 0;
				ReleaseSemaphore(&jobsLock);
				return false;
			}
			c->snapWidth = width;
			c->snapHeight = height;
		}
		int k = c->queued >= 0 ? c->queued : (c->reading == 0 ? 1 : 0);
		if (c->queued >= 0) asyncDropped++;
		if (!c->snap[k]) c->snap[k] = AllocBitMap(width, height, GetBitMapAttr(c->bitmap, BMA_DEPTH), BMF_MINPLANES | BMF_DISPLAYABLE, c->bitmap);
		if (!c->snap[k]) {
			ReleaseSemaphore(&jobsLock);
			return false;
		}
		BltBitMap(c->bitmap, 0, c->bitmapHeight - c->height, c->snap[k], 0, 0, width, height, 0xC0, 0xFF, 0);
		c->queuedTarget = t;
		c->queued = k;
		queuedCount++;
		// The newest frame read back, into this frame's target (where it
		// is now: a window may have moved).
		if (c->readyValid && present::write(c->ready, width, height, t, uni_resolve, true, present::ARGB))
			reportRows(t, height);
		c->readyFresh = false;
		// The worker's own last write, reported again from here: its report
		// may have raced with the display's.
		if (c->selfWritten) reportRows(c->selfTarget, height);
		c->selfWritten = false;
		ReleaseSemaphore(&jobsLock);
		Signal(worker, workerSignal);
		return true;
	}

	// --- The speed report: every 5 s while frames are swapped ----------
	// Where a frame's time goes, from the PPC time base (calibrated against
	// the system clock over each report's 5 s): the 68k side (the emulated
	// program and library, until it hands over commands or a frame), the
	// drawing commands (qt_execute), and the swap's four steps.
	unsigned long long timeBase() {
		ULONG hi, lo, hi2;
		do {
			__asm__ volatile ("mftbu %0" : "=r" (hi));
			__asm__ volatile ("mftb %0" : "=r" (lo));
			__asm__ volatile ("mftbu %0" : "=r" (hi2));
		} while (hi != hi2);
		return (static_cast<unsigned long long>(hi) << 32) | lo;
	}

	struct Speed {
		bool started;
		LONG ticks0;                    // DateStamp, 1/50 s within the day
		unsigned long long tb0;
		unsigned long frames, executes, bytes, overlaid;
		unsigned long long scaling;     // MorphUAE scaling pictures for a scaled display
		unsigned long long execute, finish, readBack, write;
		int reports;
	} speed;

	LONG dayTicks() {
		struct DateStamp ds;
		DateStamp(&ds);
		return ds.ds_Minute * 3000 + ds.ds_Tick;
	}

	// How frames are read back: with glReadPixels where a context's check
	// found it right and faster, else ReadPixelArray (env var
	// QuarkTexNG/ReadBack=ReadPixelArray: always). Checked with each report.
	bool readByGL = true;
	// In the background (unless QuarkTexNG/ReadBack=Sync).
	bool readAsync = true;
	// Frames shown by MorphUAE straight from the 3D bitmap (uni_rtg_overlay)
	// unless QuarkTexNG/Overlay=OFF. Checked with each report.
	bool overlayWanted = true;

	void speedStart() {
		char value[32];
		LONG got = GetVar("QuarkTexNG/ReadBack", value, sizeof(value), GVF_GLOBAL_ONLY);
		readByGL = !(got > 0 && strcasecmp(value, "ReadPixelArray") == 0);
		readAsync = !(got > 0 && strcasecmp(value, "Sync") == 0);
		overlayWanted = !(GetVar("QuarkTexNG/Overlay", value, sizeof(value), GVF_GLOBAL_ONLY) > 0
			&& strcasecmp(value, "OFF") == 0);
		speed.frames = speed.executes = speed.bytes = speed.overlaid = 0;
		speed.scaling = 0;
		asyncFrames = asyncDropped = 0;
		asyncTicks = 0;
		speed.execute = speed.finish = speed.readBack = speed.write = 0;
		speed.ticks0 = dayTicks();
		speed.tb0 = timeBase();
		speed.started = true;
	}

	// glReadPixels of the picture (the bitmap's bottom left, as TinyGL's
	// window coordinates have it) into c->pixels: bottom up, BGRA bytes.
	// Before the swap, from the buffer just drawn.
	void readGL(Context* c) {
		GLReadPixels(c->gl, 0, 0, c->width, c->height, GL_BGRA, GL_UNSIGNED_BYTE, c->pixels);
	}

	// A context's 30th frame (something drawn by then) is read both ways,
	// timed; glReadPixels (already in c->pixels, glTicks long) is used from
	// then on if it gave the same colours in less time. The locked bitmap
	// cannot be copied directly: MorphOS's 3D bitmaps (pixel format 140 =
	// 128 + BGRA32) are not laid out row by row (2026-12-09 test).
	bool checkGL(Context* c, unsigned long long glTicks) {
		size_t bytes = static_cast<size_t>(c->width) * c->height * 4;
		uint8_t* argb = static_cast<uint8_t*>(malloc(bytes));
		if (!argb) return false;
		struct RastPort rp;
		InitRastPort(&rp);
		rp.BitMap = c->bitmap;
		unsigned long long t0 = timeBase();
		ReadPixelArray(argb, 0, 0, c->width * 4, &rp, 0, c->bitmapHeight - c->height, c->width, c->height, RECTFMT_ARGB);
		unsigned long long rpaTicks = timeBase() - t0;
		unsigned long wrong = 0, lit = 0;
		for (int y = 0; y < c->height; ++y)
			for (int x = 0; x < c->width; ++x) {
				const uint8_t* q = argb + (static_cast<size_t>(y) * c->width + x) * 4;
				const uint8_t* p = c->pixels + (static_cast<size_t>(c->height - 1 - y) * c->width + x) * 4;
				if (p[2] != q[1] || p[1] != q[2] || p[0] != q[3]) ++wrong;
				if (q[1] | q[2] | q[3]) ++lit;
			}
		free(argb);
		bool use = wrong == 0 && glTicks < rpaTicks;
		unsigned long percent = rpaTicks ? static_cast<unsigned long>(glTicks * 100 / rpaTicks) : 0;
		char line[200];
		snprintf(line, sizeof(line), "read back check: glReadPixels took %lu%% of ReadPixelArray's time; %lu of %lu pixels differ "
			"(%lu not black): %s", percent, wrong, static_cast<unsigned long>(bytes / 4), lit,
			use ? "glReadPixels used from now on" : "ReadPixelArray stays");
		log(line);
		return use;
	}

	void perFrame(char* out, size_t size, unsigned long long part, unsigned long long tbPerMs) {
		unsigned long long tenths = speed.frames && tbPerMs ? part * 10 / tbPerMs / speed.frames : 0;
		snprintf(out, size, "%lu.%lu", static_cast<unsigned long>(tenths / 10), static_cast<unsigned long>(tenths % 10));
	}

	void speedCheck() {
		if (!speed.started) {
			speedStart();
			return;
		}
		LONG now = dayTicks();
		if (now < speed.ticks0) { // midnight
			speedStart();
			return;
		}
		if (now - speed.ticks0 < 250 || speed.reports >= 60) return;
		unsigned long long all = timeBase() - speed.tb0;
		unsigned long ms = static_cast<unsigned long>(now - speed.ticks0) * 20;
		unsigned long long tbPerMs = all / ms;
		unsigned long long host = speed.execute + speed.finish + speed.readBack + speed.write;
		unsigned long long side68k = all > host ? all - host : 0;
		char a[16], b[16], c[16], d[16], e[16], f[24], line[520];
		unsigned long fps10 = static_cast<unsigned long>(speed.frames * 10000 / ms);
		perFrame(a, sizeof(a), side68k, tbPerMs);
		perFrame(b, sizeof(b), speed.execute, tbPerMs);
		perFrame(c, sizeof(c), speed.finish, tbPerMs);
		perFrame(d, sizeof(d), speed.readBack, tbPerMs);
		perFrame(e, sizeof(e), speed.write, tbPerMs);
		perFrame(f, sizeof(f) - 12, speed.scaling, tbPerMs);
		strcat(f, " ms a frame");
		char g[120] = "";
		if (asyncFrames || asyncDropped) {
			unsigned long long each10 = tbPerMs ? asyncTicks * 10 / tbPerMs / (asyncFrames ? asyncFrames : 1) : 0;
			snprintf(g, sizeof(g), "; read back in the background: %lu frames, %lu.%lu ms each, %lu replaced by newer ones",
				asyncFrames, static_cast<unsigned long>(each10 / 10), static_cast<unsigned long>(each10 % 10), asyncDropped);
		}
		snprintf(line, sizeof(line), "speed: %lu frames in %lu ms = %lu.%lu a second; ms per frame: 68k side %s, "
			"drawing commands %s (%lu calls, %lu KB), GPU finish %s, read back %s, into Amiga memory %s; "
			"%lu shown straight from the 3D bitmap%s%s%s",
			speed.frames, ms, fps10 / 10, fps10 % 10, a, b,
			speed.frames ? speed.executes / speed.frames : 0, speed.frames ? speed.bytes / speed.frames / 1024 : 0, c, d, e,
			speed.overlaid, speed.scaling ? ", scaled by MorphUAE in " : "", speed.scaling ? f : "", g);
		log(line);
		speed.reports++;
		speedStart();
	}

	Context* find(int32_t id) {
		for (int i = 0; i < maxContexts; ++i)
			if (contexts[i] && contexts[i]->id == static_cast<uint32_t>(id)) return contexts[i];
		return 0;
	}

	void activate(Context* c) {
		if (c == active) return;
		active = c;
		__tglContext = c ? c->gl : 0;
		ffp::makeCurrent(c ? c->ffp : 0);
	}

	// A 3D bitmap of the size, the friend of the Workbench screen's (TinyGL
	// draws into bitmaps of the display's card), and the TinyGL context on it.
	bool attachBitmap(Context* c, int width, int height) {
		struct Screen* screen = LockPubScreen(0);
		if (!screen) {
			log("Warning: no public screen to make a 3D bitmap for");
			return false;
		}
		struct BitMap* friendBitmap = screen->RastPort.BitMap;
		ULONG depth = GetBitMapAttr(friendBitmap, BMA_DEPTH);
		if (depth < 15) {
			UnlockPubScreen(0, screen);
			log("Warning: TinyGL needs a 15-, 16- or 32-bit Workbench screen");
			return false;
		}
		c->bitmap = AllocBitMap(width, height, depth, BMF_CLEAR | BMF_MINPLANES | BMF_DISPLAYABLE | BMF_3DTARGET, friendBitmap);
		UnlockPubScreen(0, screen);
		if (!c->bitmap) {
			log("Warning: could not allocate a 3D bitmap");
			return false;
		}
		struct TagItem tags[] = {
			{TGL_CONTEXT_BITMAP, reinterpret_cast<ULONG>(c->bitmap)},
			{TGL_CONTEXT_STENCIL, TRUE},
			{TAG_DONE, 0}
		};
		if (GLAInitializeContext(c->gl, tags) <= 0) {
			log("Warning: TinyGL could not make a context on the 3D bitmap");
			FreeBitMap(c->bitmap);
			c->bitmap = 0;
			return false;
		}
		c->bitmapWidth = width;
		c->bitmapHeight = height;
		return true;
	}

	// Takes the context's pictures (address 0: all of them) off MorphUAE's
	// display, before their bitmaps go.
	void removeOverlay(Context* c, uint32_t address = 0) {
		if (!uni_rtg_overlay) return;
		struct UniRtgOverlay o;
		memset(&o, 0, sizeof(o));
		o.id = c->id;
		o.address = address;
		uni_rtg_overlay(&o);
		if (!address) c->overlaid = false;
	}

	// The last finished frame for the Amiga bitmap at address, copied (in
	// video memory) out of the 3D bitmap TinyGL draws into: MorphUAE blits
	// the picture again whenever it redraws the RTG screen, which can be
	// while the next frame is half drawn (cleared, a few objects: flicker,
	// 2026-12-09). 0 if there is no room for it.
	Context::Front* copyFront(Context* c, uint32_t address, int width, int height) {
		Context::Front* f = 0;
		for (int i = 0; i < 3 && !f; ++i) if (c->front[i].bitmap && c->front[i].address == address) f = &c->front[i];
		for (int i = 0; i < 3 && !f; ++i) if (!c->front[i].bitmap) f = &c->front[i];
		if (!f) {
			// A fourth bitmap: the one written longest ago makes room.
			f = &c->front[0];
			for (int i = 1; i < 3; ++i) if (c->front[i].used < f->used) f = &c->front[i];
		}
		if (f->bitmap && (f->address != address || f->width != width || f->height != height)) {
			removeOverlay(c, f->address);
			FreeBitMap(f->bitmap);
			f->bitmap = 0;
		}
		if (!f->bitmap) {
			f->bitmap = AllocBitMap(width, height, GetBitMapAttr(c->bitmap, BMA_DEPTH), BMF_MINPLANES | BMF_DISPLAYABLE, c->bitmap);
			if (!f->bitmap) return 0;
			f->address = address;
			f->width = width;
			f->height = height;
			f->frames = 0;
		}
		f->used = c->swaps;
		BltBitMap(c->bitmap, 0, c->bitmapHeight - c->height, f->bitmap, 0, 0, width, height, 0xC0, 0xFF, 0);
		f->frames++;
		return f;
	}

	void freeFront(Context* c) {
		removeOverlay(c);
		for (int i = 0; i < 3; ++i) {
			if (c->front[i].bitmap) FreeBitMap(c->front[i].bitmap);
			c->front[i].bitmap = 0;
		}
	}

	// MorphUAE's answer, in the log when it changes.
	void logOverlayAnswer(Context* c, unsigned long answer) {
		if (c->overlayAnswer == answer + 1) return;
		c->overlayAnswer = answer + 1;
		const char* why = answer == UNI_RTG_OVERLAY_SHOWN ? 0
			: answer == UNI_RTG_OVERLAY_NO_DISPLAY ? "the RTG display is off or its window hidden"
			: answer == UNI_RTG_OVERLAY_NO_RENDERER ? "its renderer is the CGXVideo overlay (surface and TinyGL show them)"
			: answer == UNI_RTG_OVERLAY_NO_SCALED ? "the RTG screen is shown scaled"
			: answer == UNI_RTG_OVERLAY_NO_ROOM ? "too many pictures" : "no room for the copy, or unknown";
		char line[200];
		if (!why) snprintf(line, sizeof(line), "context %lu: MorphUAE shows its frames straight from video memory",
			static_cast<unsigned long>(c->id));
		else snprintf(line, sizeof(line), "context %lu: MorphUAE does not show its frames itself (%s); they are read back",
			static_cast<unsigned long>(c->id), why);
		log(line);
	}

	void detachBitmap(Context* c) {
		if (!c->bitmap) return;
		freeSnaps(c);
		freeFront(c);
		GLADestroyContext(c->gl);
		FreeBitMap(c->bitmap);
		c->bitmap = 0;
	}

	// QuarkTex 0.53's model view matrix for a drawing area of the size:
	// Warp3D's window coordinates, and agl's start (as on Windows).
	void setMatrix(Context* c, int width, int height) {
		GLViewport(c->gl, 0, 0, width, height);
		GLMatrixMode(c->gl, GL_MODELVIEW);
		GLLoadIdentity(c->gl);
		GLScalef(c->gl, 2.0f / static_cast<float>(width), -2.0f / static_cast<float>(height), 1.0f);
		GLTranslatef(c->gl, -(static_cast<float>(width) / 2.0f), -(static_cast<float>(height) / 2.0f), 0.0f);
	}

	// The picture's size and room to read it back. The OpenGL state stays as
	// it is: a program sets its own viewport when its window changes (agl,
	// ogles2), and Warp3D keeps the matrix of its start, as with the Windows
	// host.
	bool setSize(Context* c, int width, int height) {
		size_t bytes = static_cast<size_t>(width) * height * 4;
		if (bytes > c->pixelsSize) {
			uint8_t* pixels = static_cast<uint8_t*>(malloc(bytes));
			if (!pixels) return false;
			free(c->pixels);
			c->pixels = pixels;
			c->pixelsSize = bytes;
		}
		c->width = width;
		c->height = height;
		return true;
	}

	void destroy(Context* c) {
		if (c->gl) {
			activate(c);
			qt_ogles2_forget_context();
			ffp::destroy(c->ffp);
			c->ffp = 0;
			activate(0);
			detachBitmap(c);
			GLClose(c->gl);
		}
		free(c->pixels);
		delete c;
	}

	// The QtTarget (gl/gl.h) and the QtClipTarget rectangles after it, as
	// host/quarktex.cpp reads them.
	void readTarget(const uint8_t* words, present::Target& t) {
		uint32_t w[9];
		for (int i = 0; i < 9; ++i) {
			memcpy(&w[i], words + 4 * i, 4);
			w[i] = qt_swap32(w[i]);
		}
		t.address = w[0];
		t.bytesPerRow = w[1];
		t.format = w[2];
		t.bitmapWidth = w[3];
		t.bitmapHeight = w[4];
		t.left = static_cast<int32_t>(w[5]);
		t.top = static_cast<int32_t>(w[6]);
		t.width = static_cast<int32_t>(w[7]);
		t.height = static_cast<int32_t>(w[8]);
		t.rects = 0;
		uint32_t magic, rects;
		memcpy(&magic, words + 36, 4);
		memcpy(&rects, words + 40, 4);
		if (qt_swap32(magic) == present::clipMagic && qt_swap32(rects) <= static_cast<uint32_t>(present::maxRects)) {
			t.rects = static_cast<int32_t>(qt_swap32(rects));
			for (int32_t r = 0; r < t.rects; ++r)
				for (int k = 0; k < 4; ++k) {
					uint32_t v;
					memcpy(&v, words + 44 + 16 * r + 4 * k, 4);
					t.rect[r][k] = static_cast<int32_t>(qt_swap32(v));
				}
		}
	}
}

void qt_report(const char* message) {
	log(message);
}

// An OpenGL ES program's framebuffer 0: TinyGL's own buffers of the
// context's bitmap (no framebuffer object of ours, as on Windows).
unsigned int qt_default_framebuffer() {
	return 0;
}

QT_EXPORT int __cdecl uni_init(void) {
	if (opened) return 0;
	if (!qt_runtime_open()) return UNI_ERROR_INIT_FAILED;
	qt_run_constructors();
	GfxBase = reinterpret_cast<struct GfxBase*>(OpenLibrary("graphics.library", 39));
	IntuitionBase = reinterpret_cast<struct IntuitionBase*>(OpenLibrary("intuition.library", 39));
	CyberGfxBase = OpenLibrary("cybergraphics.library", 41);
	TinyGLBase = OpenLibrary("tinygl.library", 0);
	if (!GfxBase || !IntuitionBase || !CyberGfxBase || !TinyGLBase) {
		log(!TinyGLBase ? "Warning: tinygl.library is not available" : "Warning: a system library is missing");
		if (TinyGLBase) CloseLibrary(TinyGLBase);
		if (CyberGfxBase) CloseLibrary(CyberGfxBase);
		if (IntuitionBase) CloseLibrary(reinterpret_cast<struct Library*>(IntuitionBase));
		if (GfxBase) CloseLibrary(reinterpret_cast<struct Library*>(GfxBase));
		TinyGLBase = CyberGfxBase = 0;
		IntuitionBase = 0;
		GfxBase = 0;
		return UNI_ERROR_INIT_FAILED;
	}
	opened = true;
	return 0;
}

QT_EXPORT int32_t __cdecl qt_protocol_version(struct uni*) {
	return QT_PROTOCOL_VERSION;
}

// 1: the 68k libraries leave Amiga data in its byte order (gl/gl.c
// qt_host_swaps). WinUAE's DLLs do not have this function.
QT_EXPORT int32_t __cdecl qt_host_big_endian(struct uni*) {
	return QT_HOST_BIG_ENDIAN;
}

// a1 = C string
QT_EXPORT int32_t __cdecl qt_log(struct uni* uni) {
	const char* text = amiga<const char>(uni->a1);
	if (text) log(text);
	return 0;
}

// a1 = command buffer, d1 = its length in bytes, d2 = context. Returns the
// result of the last command.
QT_EXPORT int32_t __cdecl qt_execute(struct uni* uni) {
	Context* c = find(uni->d2);
	const uint8_t* buffer = amiga<const uint8_t>(uni->a1);
	if (!c || !buffer) return 0;
	activate(c);
	// QUARKTEX_TRACE_FRAME=n: every command between a context's n-th and
	// next swap into the log (as host/quarktex.cpp on Windows).
	static long traceFrame = -2;
	if (traceFrame == -2) {
		const char* frame = getenv("QUARKTEX_TRACE_FRAME");
		traceFrame = frame && *frame ? atol(frame) : -1;
	}
	qt_w3d_trace_all = traceFrame >= 0 && c->swaps == static_cast<unsigned long>(traceFrame);
	unsigned long long t0 = timeBase();
	int32_t result = qt_decode(buffer, static_cast<uint32_t>(uni->d1), uni_resolve);
	speed.execute += timeBase() - t0;
	speed.executes++;
	speed.bytes += uni->d1;
	return result;
}

// d1 = context
QT_EXPORT int32_t __cdecl qt_free_context(struct uni* uni) {
	for (int i = 0; i < maxContexts; ++i) {
		Context* c = contexts[i];
		if (c && c->id == static_cast<uint32_t>(uni->d1)) {
			contexts[i] = 0;
			destroy(c);
		}
	}
	return 0;
}

// d1 = left, d2 = top, d3 = width, d4 = height of the drawing area; d5 =
// flags; a1 = a context to share objects with. Returns the new context's id,
// 0 on failure.
QT_EXPORT int32_t __cdecl qt_create_context(struct uni* uni) {
	int width = uni->d3, height = uni->d4;
	bool core = (uni->d5 & contextCore) != 0;
	if (uni->d5 & contextEs3) {
		log("Warning: OpenGL ES 3 (ogles3.library) does not run on TinyGL, which has no OpenGL 3; ogles2.library does");
		return 0;
	}
	bool plain = (uni->d5 & contextPlain) != 0;
	if (!core && !(uni->d5 & contextHostOrder)) {
		// It would turn its data's bytes around for a little-endian host.
		log(plain ? "Warning: this minigl.library does not know big-endian hosts; install the one of QuarkTex NG for MorphOS"
			: "Warning: this agl.library does not know big-endian hosts; install the one of QuarkTex NG for MorphOS");
		return 0;
	}
	if (!(uni->d5 & contextOffscreen)) {
		log("Warning: QuarkTex NG needs a 15-, 16- or 32-bit RTG screen on MorphOS (planar and 8-bit screens are not supported)");
		return 0;
	}
	if (uni->a1) {
		log("Warning: contexts that share objects are not supported on MorphOS");
		return 0;
	}
	if (width <= 0 || height <= 0) return 0;

	int slot = -1;
	for (int i = 0; i < maxContexts && slot < 0; ++i) if (!contexts[i]) slot = i;
	if (slot < 0) {
		log("Warning: too many contexts");
		return 0;
	}

	Context* c = new Context();
	memset(c, 0, sizeof(Context));
	c->reading = c->queued = -1; // no snapshot in the worker's hands
	if (!(c->gl = GLInit())) {
		log("Warning: TinyGL's GLInit failed");
		delete c;
		return 0;
	}
	if (!attachBitmap(c, width, height)) {
		GLClose(c->gl);
		delete c;
		return 0;
	}
	activate(0);
	if (core) c->ffp = ffp::create(c->gl, width, height);
	// agl starts with QuarkTex 0.53's matrix; minigl (QT_CONTEXT_PLAIN) with
	// OpenGL's own, as on Windows.
	else if (!plain) setMatrix(c, width, height);
	else GLViewport(c->gl, 0, 0, width, height);
	activate(c);
	// For ogles2: its shader sources and buffer copies are kept per context.
	qt_ogles2_share_context(reinterpret_cast<uintptr_t>(c->gl), 0);
	if (!setSize(c, width, height)) {
		log("Warning: out of memory for a context's picture");
		contexts[slot] = 0;
		activate(0);
		destroy(c);
		return 0;
	}

	static bool logged = false;
	if (!logged) {
		logged = true;
		const char* version = reinterpret_cast<const char*>(GLGetString(c->gl, GL_VERSION));
		const char* renderer = reinterpret_cast<const char*>(GLGetString(c->gl, GL_RENDERER));
		char line[200];
		snprintf(line, sizeof(line), "QuarkTex NG on MorphOS: TinyGL %s, %s", version ? version : "?", renderer ? renderer : "?");
		log(line);
	}

	c->id = nextId++;
	if (!nextId) nextId = 1; // 0 means no context
	contexts[slot] = c;
	return static_cast<int32_t>(c->id);
}

// d1 = left, d2 = top, d3 = width, d4 = height, d5 = context. The picture
// takes the new size.
QT_EXPORT int32_t __cdecl qt_move_window(struct uni* uni) {
	Context* c = find(uni->d5);
	int width = uni->d3, height = uni->d4;
	if (!c || width <= 0 || height <= 0 || (width == c->width && height == c->height)) return 0;
	activate(c);
	if (width > c->bitmapWidth || height > c->bitmapHeight) {
		// A larger bitmap means a new TinyGL drawable for the context.
		detachBitmap(c);
		if (!attachBitmap(c, width, height)) {
			log("Warning: could not resize a context; it draws nothing from now on");
			return 0;
		}
		log("Note: a context got a larger 3D bitmap; textures may have to be reloaded by the program");
	}
	setSize(c, width, height);
	return 0;
}

// d1 = context; a1 = the QtTarget the picture goes to (gl/gl.h), 0 for none.
QT_EXPORT int32_t __cdecl qt_swap_buffers(struct uni* uni) {
	Context* c = find(uni->d1);
	if (!c || !c->bitmap) return 0;
	activate(c);
	++c->swaps;
	const uint8_t* words = uni->a1 ? amiga<const uint8_t>(uni->a1) : 0;
	bool check = words && readByGL && !readAsync && c->glState == 0 && c->swaps >= 30;
	bool byGL = words && readByGL && (c->glState == 1 || check);
	unsigned long long t0 = timeBase(), glTicks = 0, t1, t2, t3;
	if (byGL) {
		readGL(c);
		glTicks = timeBase() - t0;
		t0 += glTicks;
	}
	GLASwapBuffers(c->gl);
	t1 = t2 = t3 = timeBase();
	if (words) {
		present::Target t;
		readTarget(words, t);
		// MorphUAE can show the bitmap itself: then the frame is read back
		// into Amiga memory only every 25th frame (so that what is there is
		// not too old when the picture goes: a screenshot, the program
		// stopping, another renderer).
		if (overlayWanted && uni_rtg_overlay && !check) {
			struct UniRtgOverlay o;
			memset(&o, 0, sizeof(o));
			o.id = c->id;
			o.width = t.width < c->width ? t.width : c->width;
			o.height = t.height < c->height ? t.height : c->height;
			o.src_x = 0;
			o.src_y = 0;
			o.address = t.address;
			o.left = t.left;
			o.top = t.top;
			o.rects = t.rects;
			for (int r = 0; r < t.rects && r < UNI_RTG_OVERLAY_MAX_RECTS; ++r)
				for (int k = 0; k < 4; ++k) o.rect[r][k] = t.rect[r][k];
			GLFinish(c->gl);
			Context::Front* f = o.width > 0 && o.height > 0 ? copyFront(c, t.address, o.width, o.height) : 0;
			o.bitmap = f ? f->bitmap : 0;
			unsigned long answer = 0;
			if (o.bitmap) answer = uni_rtg_overlay(&o);
			else removeOverlay(c);
			c->overlaid = answer == UNI_RTG_OVERLAY_SHOWN;
			logOverlayAnswer(c, answer);
			if (c->overlaid) speed.scaling += o.scale_ticks;
			t1 = timeBase();
			if (c->overlaid) {
				// Amiga memory gets one of 32 strips of rows of each frame,
				// so its copy is whole every 32 frames (for screenshots,
				// programs that read the screen, and when the picture goes)
				// without the stall of reading a whole frame back at once
				// (190 ms for 640x480 every 25th frame: The Vague #1).
				const int strips = 32;
				// Counted per Amiga bitmap: a double buffered screen's two
				// buffers each get every strip (with c->swaps each got only
				// every other one: grey bands, The Vague #1).
				int strip = static_cast<int>((f->frames - 1) % strips);
				int from = o.height * strip / strips, to = o.height * (strip + 1) / strips;
				speed.overlaid++;
				t2 = t1;
				if (to > from) {
					struct RastPort rp;
					InitRastPort(&rp);
					rp.BitMap = c->bitmap;
					ReadPixelArray(c->pixels, 0, 0, c->width * 4, &rp, 0, c->bitmapHeight - c->height + from, c->width, to - from, RECTFMT_ARGB);
					t2 = timeBase();
					present::Target part = t;
					part.top += from;
					part.height = to - from;
					if (present::write(c->pixels, c->width, to - from, part, uni_resolve, true, present::ARGB) && uni_memory_written) {
						int32_t top = part.top > 0 ? part.top : 0;
						int32_t bottom = part.top + part.height;
						if (bottom > static_cast<int32_t>(part.bitmapHeight)) bottom = static_cast<int32_t>(part.bitmapHeight);
						if (bottom > top)
							uni_memory_written(part.address + static_cast<uint32_t>(top) * part.bytesPerRow,
								static_cast<uint32_t>(bottom - top) * part.bytesPerRow);
					}
				}
				t3 = timeBase();
				words = 0;
			}
		}
	}
	if (words) {
		present::Target t;
		readTarget(words, t);
		present::Order order = present::BGRA;
		bool topDown = false;
		bool async = !check && readAsync;
		if (!async) dropJobs(c); // an older frame must not land after this one
		t2 = timeBase();
		if (async && queueFrame(c, t, c->width, c->height)) {
			t3 = timeBase();
			words = 0;
		}
	}
	if (words) {
		present::Target t;
		readTarget(words, t);
		present::Order order = present::BGRA;
		bool topDown = false;
		if (check) c->glState = checkGL(c, glTicks) ? 1 : 2;
		if (!(byGL && c->glState == 1)) {
			// The picture is the bottom left of the bitmap (the viewport's
			// origin); read it top down.
			struct RastPort rp;
			InitRastPort(&rp);
			rp.BitMap = c->bitmap;
			ReadPixelArray(c->pixels, 0, 0, c->width * 4, &rp, 0, c->bitmapHeight - c->height, c->width, c->height, RECTFMT_ARGB);
			order = present::ARGB;
			topDown = true;
		}
		t2 = timeBase();
		if (present::write(c->pixels, c->width, c->height, t, uni_resolve, topDown, order) && uni_memory_written) {
			// The rows of the target rectangle that were written to.
			int32_t top = t.top > 0 ? t.top : 0;
			int32_t bottom = t.top + (t.height < c->height ? t.height : c->height);
			if (bottom > static_cast<int32_t>(t.bitmapHeight)) bottom = static_cast<int32_t>(t.bitmapHeight);
			if (bottom > top)
				uni_memory_written(t.address + static_cast<uint32_t>(top) * t.bytesPerRow,
					static_cast<uint32_t>(bottom - top) * t.bytesPerRow);
		}
		t3 = timeBase();
	}
	speed.finish += t1 - t0;
	speed.readBack += t2 - t1 + glTicks;
	speed.write += t3 - t2;
	speed.frames++;
	speedCheck();
	GLenum code = GLGetError(c->gl);
	for (int n = 0; code != GL_NO_ERROR && n < 8; ++n, code = GLGetError(c->gl)) {
		char line[48];
		snprintf(line, sizeof(line), "TinyGL error 0x%X", static_cast<unsigned>(code));
		log(line);
	}
	return 0;
}

// d1 = context. Frames are written at the swap here, so there is nothing
// pending.
QT_EXPORT int32_t __cdecl qt_finish_frame(struct uni*) {
	return 0;
}

// --- The library (host/morphos/library.c) ---------------------------------

extern "C" void* qt_uni_symbol(const char* name) {
	static const struct { const char* name; void* address; } symbols[] = {
		{"uni_init", reinterpret_cast<void*>(&uni_init)},
		{"uni_resolve", reinterpret_cast<void*>(&uni_resolve)},
		{"uni_memory_written", reinterpret_cast<void*>(&uni_memory_written)},
		{"uni_rtg_overlay", reinterpret_cast<void*>(&uni_rtg_overlay)},
		{"qt_protocol_version", reinterpret_cast<void*>(&qt_protocol_version)},
		{"qt_host_big_endian", reinterpret_cast<void*>(&qt_host_big_endian)},
		{"qt_log", reinterpret_cast<void*>(&qt_log)},
		{"qt_execute", reinterpret_cast<void*>(&qt_execute)},
		{"qt_create_context", reinterpret_cast<void*>(&qt_create_context)},
		{"qt_free_context", reinterpret_cast<void*>(&qt_free_context)},
		{"qt_move_window", reinterpret_cast<void*>(&qt_move_window)},
		{"qt_swap_buffers", reinterpret_cast<void*>(&qt_swap_buffers)},
		{"qt_finish_frame", reinterpret_cast<void*>(&qt_finish_frame)}
	};
	if (!name) return 0;
	for (size_t i = 0; i < sizeof(symbols) / sizeof(symbols[0]); ++i)
		if (strcmp(symbols[i].name, name) == 0) return symbols[i].address;
	return 0;
}

// The last opener (the emulator) closed the library: free every context.
extern "C" void qt_library_close(void) {
	stopWorker();
	for (int i = 0; i < maxContexts; ++i) {
		if (contexts[i]) {
			Context* c = contexts[i];
			contexts[i] = 0;
			destroy(c);
		}
	}
	activate(0);
}

extern "C" void qt_library_expunge(void) {
	qt_library_close();
	if (opened) {
		CloseLibrary(TinyGLBase);
		CloseLibrary(CyberGfxBase);
		CloseLibrary(reinterpret_cast<struct Library*>(IntuitionBase));
		CloseLibrary(reinterpret_cast<struct Library*>(GfxBase));
		TinyGLBase = CyberGfxBase = 0;
		IntuitionBase = 0;
		GfxBase = 0;
		opened = false;
	}
	qt_runtime_close();
}
