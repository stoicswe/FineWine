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
   puts("frame-stats: ok");
}
