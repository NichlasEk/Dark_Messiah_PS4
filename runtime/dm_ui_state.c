#include "dm_ui_state.h"
#include <stdatomic.h>

/* Match Win32's display counter and NULL cursor, independently of the
 * controller's FPS/menu heuristic. Video suppression is scoped to live Binks. */
static _Atomic int32_t display_count;
static _Atomic uint32_t cursor_handle = 0x62000002u;
static _Atomic unsigned videos;

int32_t dm_ui_show_cursor(int show) {
    int32_t delta = show ? 1 : -1;
    return atomic_fetch_add(&display_count, delta) + delta;
}
uint32_t dm_ui_set_cursor(uint32_t handle) {
    return atomic_exchange(&cursor_handle, handle);
}
void dm_ui_video_open(void) { atomic_fetch_add(&videos, 1u); }
void dm_ui_video_close(void) { atomic_fetch_sub(&videos, 1u); }
int dm_ui_cursor_visible(int fps_mode) {
    return !fps_mode && atomic_load(&display_count) >= 0 &&
        atomic_load(&cursor_handle) != 0 && atomic_load(&videos) == 0;
}
