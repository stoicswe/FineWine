/* SPDX-License-Identifier: MIT */
/* cc -std=c11 -Wall -Werror -I<patched mesa>/src tests/kosmickrisp/frame-stats.c -o frame-stats */
#include <assert.h>
#include <stdio.h>
#include "vulkan/wsi/wsi_metal_frame_stats.h"

int main(void)
{
   struct wsi_metal_frame_stats s = {0}, other = {0};
   struct wsi_metal_report r = {0};
   struct wsi_metal_activity a = {0};
   /* Discard repeated/late/unshown timestamps. A hidden window breaks
    * the interval, not the accumulated sample. */
   assert(!wsi_metal_frame_tick(&s, 1, false, a, &r));
   assert(!wsi_metal_frame_tick(&s, 0, false, a, &r));
   assert(!wsi_metal_frame_tick(&s, 1, false, a, &r));
   assert(!wsi_metal_frame_tick(&s, .5, false, a, &r));
   assert(!wsi_metal_frame_tick(&s, 1.05, false, a, &r));
   assert(!wsi_metal_frame_tick(&s, 0, true, a, &r));
   assert(!wsi_metal_frame_tick(&s, 20, false, a, &r));
   assert(s.report.intervals == 1 && !s.report.slow);
   assert(!wsi_metal_frame_tick(&other, 25, false, a, &r));
   /* A call spans two callback intervals. Another begins and ends
    * between callbacks. The archive and a wait can overlap. */
   a.active++;
   assert(!wsi_metal_frame_tick(&s, 20.08, false, a, &r));
   a.active--;
   a.pipelines++;
   assert(!wsi_metal_frame_tick(&s, 20.20, false, a, &r));
   a.libraries++;
   assert(!wsi_metal_frame_tick(&s, 20.30, false, a, &r));
   a.hits++;
   a.waits++;
   assert(!wsi_metal_frame_tick(&s, 20.36, false, a, &r));
   assert(!wsi_metal_frame_tick(&s, 20.60, false, a, &r));
   for (unsigned i = 1; i <= 467; ++i)
      assert(!wsi_metal_frame_tick(&s, 20.60 + i * .02, false, a, &r));
   assert(wsi_metal_frame_tick(&s, 29.96, false, a, &r));
   assert(r.intervals == 474 && r.slow == 5 && r.severe == 2);
   assert(r.p99_ms == 60 && r.max_ms > 239.99 && r.max_ms < 240.01);
   assert(r.builds == 3 && r.only_hits == 1 && r.waits == 1);
   assert(!other.report.intervals && !s.report.intervals);
   assert(!wsi_metal_frame_tick(&s, 30.02, false, a, &r));
   assert(!s.report.builds && !s.report.only_hits && !s.report.waits);
   assert(wsi_metal_frame_tick(&s, 41, false, a, &r));
   assert(r.intervals == 2 && r.p99_ms == 1000 && r.max_ms > 10979);
   assert(r.severe_builds == 0 && !r.measured && !r.vm_pairs);

   /* Preparation belongs to the displayed drawable. A late callback for an
    * older frame must not advance its time or the process counters. */
   s = (struct wsi_metal_frame_stats){0};
   a = (struct wsi_metal_activity){ .prepared = 49.96, .vm_valid = true,
                                   .decompressions = UINT32_MAX - 2 };
   assert(!wsi_metal_frame_tick(&s, 50, false, a, &r));
   a.prepared += .12;
   a.decompressions = 2;
   a.swapins++;
   a.active = 1;
   a.acquire_ms = 8;
   assert(!wsi_metal_frame_tick(&s, 50.12, false, a, &r));
   assert(!wsi_metal_frame_tick(&s, 50.06, false, (struct wsi_metal_activity){0}, &r));
   a.prepared += .02;
   a.active = 0;
   a.acquire_ms = 1;
   a.slow_gpu++;
   assert(!wsi_metal_frame_tick(&s, 50.20, false, a, &r));
   a.swapins++;
   a.decompressions += 7;
   a.prepared += .02;
   assert(!wsi_metal_frame_tick(&s, 50.22, false, a, &r));
   a.vm_valid = false;
   a.prepared = 61; /* Impossible preparation after presentation. */
   assert(wsi_metal_frame_tick(&s, 60.5, false, a, &r));
   assert(r.severe_builds == 1 && r.builds == 2 && r.slow == 3);
   assert(r.measured == 2 && r.late == 1 && r.growing == 1);
   assert(r.gpu == 1 && r.acquired == 1 && r.max_acquire_ms == 8);
   assert(r.max_prepare_gap_ms > 119.99 && r.max_prepare_gap_ms < 120.01);
   assert(r.max_to_show_ms > 99.99 && r.max_to_show_ms < 100.01);
   assert(r.vm_pairs == 3 && r.slow_vm_pairs == 2);
   assert(r.swapped == 2 && r.slow_swapped == 1);
   assert(r.decompressions == 12 && r.slow_decompressions == 5);
   puts("frame-stats: ok");
}
