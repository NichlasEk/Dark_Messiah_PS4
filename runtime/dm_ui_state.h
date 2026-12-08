#ifndef DM_UI_STATE_H
#define DM_UI_STATE_H
#include <stdint.h>
int32_t dm_ui_show_cursor(int show);
uint32_t dm_ui_set_cursor(uint32_t handle);
void dm_ui_video_open(void);
void dm_ui_video_close(void);
int dm_ui_cursor_visible(int fps_mode);
#endif
