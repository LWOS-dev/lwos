#ifndef LW_HID_H
#define LW_HID_H

/* Local input, independent of any window or PS/2 packet format.
 * Drain poll() to VK_NONE, acknowledge motion with position(), then wait().
 * Only the foreground input owner can consume events. */
typedef struct _RM_MOUSE_POS { int x, y; } LW_HID_POSITION;
typedef struct {
    int (*poll)(void);
    int (*position)(LW_HID_POSITION *out);
    void (*wait)(void);
} LW_HID_SOURCE;

#endif
