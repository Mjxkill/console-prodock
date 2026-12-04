/* Host MMIO/workqueue boundary for the actual shared display driver's timing paths. */
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include "prodock-validate.h"

typedef uint64_t u64;
typedef uint32_t u32;
typedef uint16_t u16;
typedef uint8_t u8;
typedef unsigned spinlock_t;
struct mutex { int held; };
struct miscdevice { unsigned dummy; };
struct fb_deferred_io { unsigned dummy; };
struct work_struct { unsigned dummy; };
struct delayed_work { struct work_struct work; };
#define __iomem
#define READ_ONCE(v) (v)
#define HZ 250
#define max(a, b) ((a) > (b) ? (a) : (b))
#define container_of(p, type, field) ((type *)((char *)(p) - offsetof(type, field)))
#define to_delayed_work(p) container_of(p, struct delayed_work, work)

static u64 ticks;
/* Linux on RV32 exposes the low word as jiffies and compares it modulo 2^32. */
#define jiffies ((u32)ticks)
#define get_jiffies_64() (ticks)
#define time_before(a, b) ((int32_t)((u32)(a) - (u32)(b)) < 0)
#include "driver_state.inc"

static int render_result;
static unsigned rendered, deferred;

static void mutex_lock(struct mutex *lock) { assert(!lock->held); lock->held = 1; }
static void mutex_unlock(struct mutex *lock) { assert(lock->held); lock->held = 0; }

static void schedule_delayed_work(struct delayed_work *work, unsigned delay)
{
    (void)work;
    assert(delay == HZ / 20);
    ++deferred;
}

static int text_present(struct prodock_gpu *gpu)
{
    assert(gpu->lock.held);
    ++rendered;
    return render_result;
}
#include "driver_paths.inc"

static void flush_at(struct prodock_gpu *gpu, u64 when, bool expect_delay, const char *why)
{
    ticks = when;
    deferred = rendered = 0;
    text_flush(&gpu->text_work.work);
    if (deferred != (unsigned)expect_delay || rendered != (unsigned)!expect_delay) {
        fprintf(stderr, "%s: expected delay=%d, observed deferred=%u rendered=%u\n",
                why, expect_delay, deferred, rendered);
        exit(EXIT_FAILURE);
    }
}

static void game_at(struct prodock_gpu *gpu, u64 when, int result)
{
    struct prodock_scene scene = {.base = 0x800000, .stride = 2560, .format = 3};
    ticks = when;
    render_result = result;
    mutex_lock(&gpu->lock); /* gpu_ioctl serializes the public call with text_flush. */
    assert(present(gpu, &scene) == result);
    mutex_unlock(&gpu->lock);
    render_result = 0;
}

int main(void)
{
    struct prodock_gpu gpu = {.opened = true, .text_ready = true, .text_dirty = true,
                              .width = 1280, .height = 720, .pitch = 2560};
    const u64 wrap = UINT64_C(1) << 32;

    flush_at(&gpu, wrap - 300*HZ, false, "cold open before first wrap");
    flush_at(&gpu, wrap, false, "open at wrap without a game frame");
    game_at(&gpu, wrap, -EIO);
    flush_at(&gpu, wrap, false, "failed first PRESENT");
    game_at(&gpu, wrap, 0);
    flush_at(&gpu, wrap + 1, true, "first real PRESENT at low tick zero");
    flush_at(&gpu, wrap + 12, false, "exclusive deadline");
    game_at(&gpu, 2*wrap - 4, 0);
    flush_at(&gpu, 2*wrap + 2, true, "cross low-word wrap");
    game_at(&gpu, 2*wrap + 3, 0);
    game_at(&gpu, 2*wrap + 6, -EIO);
    flush_at(&gpu, 2*wrap + 14, true, "second PRESENT extends priority");
    flush_at(&gpu, 2*wrap + 15, false, "failed PRESENT leaves deadline alone");
    flush_at(&gpu, 2*wrap + 15 + wrap/2, false, "idle through half a low-word cycle");
    flush_at(&gpu, 3*wrap + 7, false, "idle through a full low-word cycle");
    game_at(&gpu, 3*wrap + 8, 0);
    gpu.opened = false;
    flush_at(&gpu, 3*wrap + 9, false, "closed client");
    gpu.opened = true;
    flush_at(&gpu, 3*wrap + 9, true, "opened during a real priority interval");
    assert(gpu.game_presents == 4);
    puts("PASS shared driver's first PRESENT, wrap, repeated PRESENTs, expiry and idle");
}
