#include "crt.h"

int main(void) {
    DWORD window = lw_env->vi.window_id;
    /* Keep the cursor outside the visible cells. */
    lw_env->vi.txt->cursor = LW_TEXT_COLS * LW_TEXT_LINES;
    for (;;) {
        LW_WINDOW_EVENT event;
        int rc;
        while ((rc = rm_window_poll(window, &event)) == 1) {
            if (event.type == LW_WINDOW_KEY && event.value == VK_ESC)
                return 0;
        }
        if (rc < 0 || rm_window_wait(window) != RM_OK)
            return -1;
    }
}
