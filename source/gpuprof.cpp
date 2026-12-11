// GPU timeline profiling (gl3dsGpuProfile, see gl3ds.h).
//
// citro3d queues a frame's GPU work in its gx queue (command lists split by C3D_FrameSplit, memory fills, texture
// copies, the display transfers of C3D_FrameEnd) and runs the queue when the frame ends, one entry after the other.
// While profiling, Opengl3DS notes the kind and the current marker label of every entry it adds and a GSP event
// callback stamps every completion interrupt; once the run is complete (the next C3D_FrameBegin returned), an entry
// took the time from the previous completion (or the queue start) to its own.
//
// Command lists can't be timed by their P3D interrupt: one list may raise several (Citra: 5 P3D for 3 lists, varying
// by content). Every command list is therefore followed by a FENCE: a memory fill of a private 256-byte VRAM buffer
// (one buffer, PSC0 — the hardware rule for fills), which starts when the list is done and takes microseconds; its PSC0
// interrupt ends the list's time. Fills (PSC0) and transfers (PPF) raise exactly one interrupt each and are matched in
// order within their class.
#include "gl_internal.h"
#include <atomic>
#include <cstring>

namespace gl3ds {

bool g_profOn = false;

namespace {

enum Kind : uint8_t { K_LIST = 0, K_FENCE = 1, K_FILL = 2, K_COPY = 3, K_PRESENT = 4 };
// interrupt classes: 0 = PSC0 / PSC1 (memory fill, fence), 1 = PPF (texture copy / display transfer); -1 = untimed
inline int classOf(uint8_t kind) { return kind == K_LIST ? -1 : kind <= K_FILL ? 0 : 1; }

struct Ev {
    uint64_t tick;
    uint8_t cls;
};
constexpr uint32_t kRing = 512;  // interrupts kept (a run has at most ~60)
Ev g_ev[kRing];
std::atomic<uint32_t> g_evSeq{0};
std::atomic<unsigned> g_counts[5];  // PSC0, PSC1, P3D, PPF, DMA

constexpr GSPGPU_Event kEvents[5] = {GSPGPU_EVENT_PSC0, GSPGPU_EVENT_PSC1, GSPGPU_EVENT_P3D, GSPGPU_EVENT_PPF, GSPGPU_EVENT_DMA};
constexpr int kClassOfEvent[5] = {0, 0, -1, 1, -1};

// GSP event thread: one producer
void onEvent(void* data) {
    const int i = (int)(intptr_t)data;
    g_counts[i].fetch_add(1, std::memory_order_relaxed);
    const int cls = kClassOfEvent[i];
    if (cls < 0) return;
    const uint32_t s = g_evSeq.load(std::memory_order_relaxed);
    g_ev[s % kRing] = {svcGetSystemTick(), (uint8_t)cls};
    g_evSeq.store(s + 1, std::memory_order_release);
}

// labels: interned for the whole session (gl3dsGpuSection.label points here); 0 = "other"
constexpr int kLabels = 48, kLabelLen = 32;
char g_labels[kLabels][kLabelLen] = {"other"};
int g_labelCount = 1;
uint8_t g_cur = 0;

uint8_t intern(const char* s) {
    if (!s || !*s) return 0;
    for (int i = 0; i < g_labelCount; i++)
        if (!std::strncmp(g_labels[i], s, kLabelLen - 1)) return (uint8_t)i;
    if (g_labelCount >= kLabels) return 0;
    std::strncpy(g_labels[g_labelCount], s, kLabelLen - 1);
    g_labels[g_labelCount][kLabelLen - 1] = 0;
    return (uint8_t)g_labelCount++;
}

struct Entry {
    uint8_t kind, label;
};
constexpr int kEntries = 96;  // per run (citro3d's queue holds 32)
struct Run {
    Entry e[kEntries];
    int n = 0;
    bool overflow = false;
};
Run g_rec;                   // entries added in the current frame (since the last queue run)
Run g_sub;                   // the submitted run, complete after the next C3D_FrameBegin
bool g_subPending = false, g_subFinal = false;
unsigned g_subFrame = 0;
uint32_t g_subEvFirst = 0;
uint64_t g_subStart = 0, g_subBefore = 0;

gl3dsGpuFrame g_acc;         // the frame being accumulated
gl3dsGpuFrame g_done;        // the newest completed frame
bool g_doneNew = false;

u32* g_fence = nullptr;      // 256 bytes of VRAM (linear memory if VRAM is full)
bool g_fenceVram = false;
constexpr u32 kFenceBytes = 256;

constexpr double kTicksPerMs = SYSCLOCK_ARM11 / 1000.0;

void note(uint8_t kind) {
    if (g_rec.n < kEntries) g_rec.e[g_rec.n++] = {kind, g_cur};
    else g_rec.overflow = true;
}

void resetAcc() {
    std::memset(&g_acc, 0, sizeof g_acc);
    g_acc.complete = 1;
}

gl3dsGpuSection* sectionOf(uint8_t label) {
    for (unsigned i = 0; i < g_acc.sectionCount; i++)
        if (g_acc.sections[i].label == g_labels[label]) return &g_acc.sections[i];
    if (g_acc.sectionCount >= GL3DS_GPU_MAX_SECTIONS) label = 0;
    for (unsigned i = 0; i < g_acc.sectionCount; i++)
        if (g_acc.sections[i].label == g_labels[label]) return &g_acc.sections[i];
    if (g_acc.sectionCount >= GL3DS_GPU_MAX_SECTIONS) return &g_acc.sections[GL3DS_GPU_MAX_SECTIONS - 1];
    gl3dsGpuSection* s = &g_acc.sections[g_acc.sectionCount++];
    s->label = g_labels[label];
    return s;
}

// a command list was queued: the fence fill after it times it (see the top of the file)
void fence() {
    GX_MemoryFill(g_fence, 0, (u32*)((u8*)g_fence + kFenceBytes), BIT(0) | (2 << 8), nullptr, 0, nullptr, 0);
    note(K_FENCE);
    G.queueEntries++;
}

}  // namespace

// C3D_FrameSplit while profiling: it queues a command list when commands were recorded since the last one
void profSplit() {
    u32 offset = 0;
    GPUCMD_GetBuffer(nullptr, nullptr, &offset);
    C3D_FrameSplit(0);
    if (!offset) return;
    note(K_LIST);
    fence();
}
void profNoteFill() { note(K_FILL); }
void profNoteCopy() { note(K_COPY); }

// before C3D_FrameEnd: its split is done here (fenced; C3D_FrameEnd then finds nothing to split), its display transfers
// to the used screen targets are noted, the run's interrupts start here
void profBeforeFrameEnd() {
    profSplit();
    for (int i = 0; i < 3; i++)
        if (G.screens[i] && G.screens[i]->used) note(K_PRESENT);
    g_subEvFirst = g_evSeq.load(std::memory_order_acquire);
    g_subBefore = svcGetSystemTick();
}
void profAfterFrameEnd(bool final, unsigned frame) {
    g_subStart = svcGetSystemTick();
    g_sub = g_rec;
    g_rec.n = 0;
    g_rec.overflow = false;
    g_subPending = true;
    g_subFinal = final;
    g_subFrame = frame;
}

// after C3D_FrameBegin returned: the submitted run is complete (its last interrupts may still be on their way)
void profRunFinished() {
    if (!g_subPending) return;
    g_subPending = false;
    int need[2] = {0, 0};
    for (int i = 0; i < g_sub.n; i++) {
        const int c = classOf(g_sub.e[i].kind);
        if (c >= 0) need[c]++;
    }
    uint32_t end = 0;
    const uint64_t w0 = svcGetSystemTick();
    for (int tries = 0; tries < 100; tries++) {
        end = g_evSeq.load(std::memory_order_acquire);
        int have[2] = {0, 0};
        for (uint32_t s = g_subEvFirst; s != end && s - g_subEvFirst < kRing; s++) have[g_ev[s % kRing].cls]++;
        if (have[0] >= need[0] && have[1] >= need[1]) break;
        svcSleepThread(30000);  // 30 us: the GSP thread delivers the last interrupt
    }
    G.frameWaitTicks += svcGetSystemTick() - w0;  // a wait, not CPU work of the frame (gl3dsStats.waitMs)
    // the queue starts inside C3D_FrameEnd, after its data cache flush: its start is taken when C3D_FrameEnd
    // returned, unless the first entry completed before that (then from the call, flush included)
    uint64_t start = g_subStart;
    if (end != g_subEvFirst && g_ev[g_subEvFirst % kRing].tick < start) start = g_subBefore;
    uint32_t ptr[2] = {g_subEvFirst, g_subEvFirst};
    uint64_t prev = start, last = start;
    bool complete = !g_sub.overflow;
    for (int i = 0; i < g_sub.n && complete; i++) {
        const Entry& e = g_sub.e[i];
        const int c = classOf(e.kind);
        if (c < 0) continue;  // a command list: timed by the fence after it
        while (ptr[c] != end && g_ev[ptr[c] % kRing].cls != c) ptr[c]++;
        if (ptr[c] == end) {
            complete = false;
            break;
        }
        const uint64_t t = g_ev[ptr[c] % kRing].tick;
        ptr[c]++;
        const float ms = t > prev ? (float)((double)(t - prev) / kTicksPerMs) : 0.0f;
        if (t > prev) prev = t;
        if (t > last) last = t;
        if (e.kind == K_PRESENT) {
            g_acc.presentMs += ms;
            continue;
        }
        gl3dsGpuSection* s = sectionOf(e.label);
        s->ms += ms;
        if (e.kind == K_FENCE) s->lists++;
        else if (e.kind == K_FILL) s->fills++;
        else s->copies++;
    }
    g_acc.gpuMs += (float)((double)(last - start) / kTicksPerMs);
    g_acc.submitMs += (float)((double)(g_subStart - g_subBefore) / kTicksPerMs);
    g_acc.runs++;
    if (!complete) g_acc.complete = 0;
    if (g_subFinal) {
        g_acc.frame = g_subFrame;
        g_done = g_acc;
        g_doneNew = true;
        resetAcc();
    }
}

// a new frame records under "other" until its first marker
void profFrameStart() { g_cur = 0; }

}  // namespace gl3ds

using namespace gl3ds;

void gl3dsGpuProfile(int enable) {
    const bool on = enable != 0;
    if (on == g_profOn) return;
    if (on) {
        if (!g_fence) {
            g_fence = (u32*)vramAlloc(kFenceBytes);
            g_fenceVram = g_fence != nullptr;
            if (!g_fence) g_fence = (u32*)linearAlloc(kFenceBytes);
            if (!g_fence) return;
        }
        for (auto& c : g_counts) c.store(0, std::memory_order_relaxed);
        g_rec.n = 0;
        g_rec.overflow = false;
        g_subPending = false;
        g_doneNew = false;
        g_cur = 0;
        resetAcc();
        // a frame already being recorded has entries that were not noted: its numbers are partial
        if (G.inFrame) g_acc.complete = 0;
    }
    for (int i = 0; i < 5; i++) gspSetEventCallback(kEvents[i], on ? onEvent : nullptr, (void*)(intptr_t)i, false);
    g_profOn = on;
    if (!on && g_fence && !G.inFrame) {
        // no queued fill uses it any more (outside a frame the queue has completed)
        if (g_fenceVram) vramFree(g_fence);
        else linearFree(g_fence);
        g_fence = nullptr;
    }
}

int gl3dsGpuProfiling(void) { return g_profOn ? 1 : 0; }

const char* gl3dsGpuMarker(const char* label) {
    if (!g_profOn) return nullptr;
    const char* prev = g_labels[g_cur];
    const uint8_t id = intern(label);
    if (id == g_cur) return prev;
    if (G.inFrame) {
        // the commands recorded so far keep the previous label: they become their own command list
        flushPending();
        checkCommandSpace(64);
        profSplit();
        G.queueEntries++;
    }
    g_cur = id;
    return prev;
}

int gl3dsGetGpuFrame(gl3dsGpuFrame* out) {
    if (!g_profOn || !g_doneNew) return 0;
    if (out) *out = g_done;
    g_doneNew = false;
    return 1;
}

void gl3dsGpuEventCounts(unsigned counts[5]) {
    for (int i = 0; i < 5; i++) counts[i] = g_counts[i].load(std::memory_order_relaxed);
}
