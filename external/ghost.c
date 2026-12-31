#include "default_volume.h"
// gui host
#include "abi.h"
#include "resman.h"
#include "gui.h"
#include "app.h"
#include "task.h"

PVOID *lw_abi_base;
PVOID *rm_base;
static GUI_DISPLAY display;
typedef struct {
    GUI_TEXT_WINDOW view;
    DWORD task;
    RM_TEXT_SNAPSHOT snapshot;
    int visible;
} TEXT_WINDOW;

enum { WINDOW_LIMIT = 4 };
static TEXT_WINDOW windows[WINDOW_LIMIT];
static TEXT_WINDOW *layers[WINDOW_LIMIT]; /* bottom to top */
static int count;
static TEXT_WINDOW *blank;
static DWORD focus_window;
static PCSTR error_message;

static void update_windows(void) {
    static RM_TEXT_SNAPSHOT next;
    int remaining = count;
    int focus_alive = 0;
    for (int i = 0; i < count; i++) layers[i]->visible = 0;
    for (DWORD slot = 0; remaining && slot < 32; slot++) {
        if (rm_text_snapshot(slot, &next) != RM_OK) continue;
        for (int i = 0; i < count; i++) {
            TEXT_WINDOW *window = layers[i];
            if (window->task != next.task_id) continue;
            window->snapshot = next;
            window->view.caption = window->snapshot.caption;
            window->visible = 1;
            if (next.window_id == focus_window && next.task_state != TASK_DEAD)
                focus_alive = 1;
            remaining--;
            break;
        }
    }
    if (!focus_alive) focus_window = 0;
}

static int set_focus(DWORD id) {
    if (focus_window == id) return 1;
    LW_WINDOW_EVENT event = {LW_WINDOW_FOCUS, 0};
    if (focus_window && rm_window_send(focus_window, &event) != RM_OK) {
        error_message = "Cannot release focus";
        return 0;
    }
    focus_window = 0;
    event.value = 1;
    if (id && rm_window_send(id, &event) != RM_OK) {
        error_message = "Cannot acquire focus";
        return 0;
    }
    focus_window = id;
    error_message = 0;
    return 1;
}

static void remove_layer(TEXT_WINDOW *window) {
    int i = 0;
    while (layers[i] != window) i++;
    for (; i + 1 < count; i++) layers[i] = layers[i+1];
    layers[--count] = 0;
}

static struct {
    TEXT_WINDOW *window;
    RECT preview;
    int offset_x, offset_y;
    int drawn;
} drag;

static int clamp_origin(int value, int limit) {
    if (value < 0 || limit < 0) return 0;
    return value > limit ? limit : value;
}

static void position_preview(LW_HID_POSITION pos) {
    drag.preview.x = clamp_origin(pos.x - drag.offset_x, (int)display.width - drag.preview.w);
    drag.preview.y = clamp_origin(pos.y - drag.offset_y, (int)display.height - drag.preview.h);
}

static TEXT_WINDOW *pressed_close;
static DWORD pressed_id;

static void click_window(int x, int y) {
    for (int i = count - 1; i >= 0; i--) {
        TEXT_WINDOW *window = layers[i];
        if (!window->visible || !gui_text_window_contains(&window->view, x, y))
            continue;
        if (gui_close_contains(&window->view, x, y)) {
            pressed_close = window;
            pressed_id = window->snapshot.window_id;
            return;
        }
        DWORD id = window->snapshot.task_state == TASK_DEAD ? 0 : window->snapshot.window_id;
        if (set_focus(id)) {
            remove_layer(window);
            layers[count++] = window;
            if (gui_title_contains(&window->view, x, y)) {
                drag.window = window;
                drag.preview = gui_text_window_rect(&window->view);
                drag.offset_x = x - drag.preview.x;
                drag.offset_y = y - drag.preview.y;
                drag.drawn = 0;
            }
        }
        return;
    }
    set_focus(0);
}

static void launch_window(int is_blank, int activate) {
    if (count == WINDOW_LIMIT) {
        error_message = "Window limit reached";
        return;
    }
    TEXT_WINDOW *window = windows;
    while (window->task) window++;
    DWORD task;
    PCSTR path = is_blank ? "/BLANK.EXE" : "/CCP.EXE";
    DWORD slot;
    PBLKDEV device=lw_default_device(&slot);
    if (lw_app_launch_partition(device,slot, path, 0, &task) != RM_OK) {
        error_message = "Window launch failed";
        return;
    }
    window->task = task;
    int offset = (int)(window - windows);
    window->view = (GUI_TEXT_WINDOW){.x=16+40*offset, .y=48+32*offset};
    if (is_blank) {
        blank = window;
        window->view = (GUI_TEXT_WINDOW){.x=64, .y=72, .cols=40, .lines=12};
    }
    layers[count++] = window;
    error_message = 0;
    update_windows();
    if (activate && window->visible && window->snapshot.task_state != TASK_DEAD)
        set_focus(window->snapshot.window_id);
}

static int close_window(TEXT_WINDOW *window) {
    int code;
    /* Test host only: force termination until cooperative close is supported. */
    if (window->snapshot.task_state != TASK_DEAD)
        rm_task_kill(window->task);
    if (rm_task_reap(window->task, &code) != RM_OK) {
        error_message = "Window close failed";
        return 0;
    }
    if (focus_window == window->snapshot.window_id) focus_window = 0;
    if (window == blank) blank = 0;
    remove_layer(window);
    window->task = 0;
    error_message = 0;
    return 1;
}

static void blank_key(int key) {
    GUI_TEXT_WINDOW *view = &blank->view;
    if (key == VK_ESC) {
        close_window(blank);
        return;
    }
    if (key == VK_F2 && count > 1) {
        int was_top = layers[count-1] == blank;
        remove_layer(blank);
        if (was_top) {
            for (int i = count; i > 0; i--) layers[i] = layers[i-1];
            layers[0] = blank;
        } else layers[count] = blank;
        count++;
    }
    if (key == VK_F3) view->y = view->y == 72 ? 144 : 72;
    if (key == VK_LEFT && view->cols > GUI_MIN_COLS) view->cols--;
    if (key == VK_RIGHT && view->cols < (int)LW_TEXT_COLS) view->cols++;
    if (key == VK_UP && view->lines > GUI_MIN_LINES) view->lines--;
    if (key == VK_DOWN && view->lines < (int)LW_TEXT_LINES) view->lines++;
}

static void draw_windows(void) {
    gui_draw_desktop(blank ?
        "X: TEST KILL   F2: swap layers   F3: move BLANK   Arrows: resize   Esc: close BLANK" :
        "X: TEST KILL   Desktop: N new CCP   B blank window   Esc exit");
    for (int i = 0; i < count; i++) {
        TEXT_WINDOW *window = layers[i];
        if (window->visible)
            gui_draw_text_window(&window->view, &window->snapshot,
                                 focus_window == window->snapshot.window_id);
    }
    if (error_message) gui_draw_error(error_message);
}

static void draw_preview(LW_HID_POSITION pos) {
    if (drag.drawn) {
        if (pos.x == mouse_rect.info.x && pos.y == mouse_rect.info.y) return;
        gfx_update_rect(&mouse_rect.info);
        gfx_drag_outline(&drag.preview, 0);
    } else {
        /* Commit the click's focus and stacking change once. */
        draw_windows();
        gfx_update();
        drag.drawn = 1;
    }
    position_preview(pos);
    gfx_drag_outline(&drag.preview, 1);
    gui_draw_pointer(pos.x, pos.y, 1, &display);
    gfx_update_rect(&mouse_rect.info);
    rectp_restore(&mouse_rect, &display);
}

__attribute__((section(".text.start")))
int lwp_main(const LW_ENV *env) {
    if (!env || env->version != LW_ENV_VERSION ||
        env->size < sizeof(*env) || !env->abi)
        return -1;
    lw_abi_base = env->abi;
    rm_base=env->rm;
    if (!LW_HAS_HID()) return RM_ERR_ABI;
    const LW_HID_SOURCE *input=lw_hid_get();
    if (!input) return RM_ERR_NOT_READY;
    SESSION_INFO info;
    int managed=rm_version && rm_version()>=6 && rm_session && !rm_session->query(0,&info)
        && info.foreground>=0;
    if (managed && rm_session->role()!=SESSION_GHOST) return RM_ERR_NOT_READY;
    int rc=gui_open(&display);
    if (rc!=RM_OK)return rc;
    if (rm_text_host(1)!=RM_OK) {
        gui_close(&display);
        return RM_ERR_NOT_READY;
    }
    LW_HID_POSITION pos = {(int)display.width/2, (int)display.height/2};
    mouse_rect.info.x=0,mouse_rect.info.y=0;
    mouse_rect.info.w=10,mouse_rect.info.h=10;
    rectp_alloc(&mouse_rect);
    int running=1;
    int pointer_pressed=0;
    launch_window(0, 0);
    DWORD epoch=0;
    if (managed && (!count || rm_session->ready())) {
        rm_text_host(0);
        gui_close(&display);
        return RM_ERR_NOT_READY;
    }
    while (running) {
        int key;
        if (managed) {
            rm_session->query(0,&info);
            if (info.owner!=info.task) { input->wait(); continue; }
            if (epoch!=info.epoch) {
                epoch=info.epoch;
                drag.window=0;
                pressed_close=0;
                pointer_pressed=0;
            }
        }
        if (!drag.window) update_windows();
        while ((key=input->poll())!=VK_NONE) {
            if (pressed_close) {
                if (key == (VK_LBUTTON | VK_KEYUP)) {
                    input->position(&pos);
                    if (pressed_close->visible && pressed_close->snapshot.window_id == pressed_id &&
                        gui_close_contains(&pressed_close->view, pos.x, pos.y))
                        close_window(pressed_close);
                } else if (key != VK_ESC) {
                    continue;
                }
                pressed_close = 0;
                pointer_pressed = 0;
                continue;
            }
            if (drag.window) {
                if (key == (VK_LBUTTON | VK_KEYUP)) {
                    input->position(&pos);
                    position_preview(pos);
                    drag.window->view.x = drag.preview.x;
                    drag.window->view.y = drag.preview.y;
                } else if (key != VK_ESC) {
                    continue;
                }
                drag.window = 0;
                pointer_pressed = 0;
                update_windows();
                continue;
            }
            if (key==VK_LBUTTON) {
                input->position(&pos);
                click_window(pos.x, pos.y);
            }
            if (blank && (key == VK_F2 || key == VK_F3 ||
                ((!focus_window || focus_window == blank->snapshot.window_id) &&
                 (key == VK_ESC || (key >= VK_UP && key <= VK_RIGHT))))) {
                blank_key(key);
                continue;
            }
            if (!focus_window && (key == 'n' || key == 'N')) {
                launch_window(0, 1);
                continue;
            }
            if (!blank && !focus_window && (key == 'b' || key == 'B')) {
                launch_window(1, 1);
                continue;
            }
            if (key>=0 && key<VK_LBUTTON && focus_window) {
                LW_WINDOW_EVENT event={LW_WINDOW_KEY,key};
                int rc=rm_window_send(focus_window,&event);
                error_message = rc ? "Window input unavailable" : 0;
                continue;
            }
            if (key == VK_ESC) {
                while (count && close_window(layers[count-1])) {}
                if (!count) {
                    running = 0;
                    break;
                }
            }
            if (key==VK_LBUTTON) pointer_pressed=1;
            if (key==(VK_LBUTTON|VK_KEYUP)) pointer_pressed=0;
        }
        input->position(&pos);
        if (managed) {
            DWORD frame=rm_session->begin();
            if (!frame) continue;
            if (frame!=epoch) { rm_session->end(0); continue; }
        }
        if (drag.window) {
            draw_preview(pos);
        } else {
            draw_windows();
            gui_draw_pointer(pos.x,pos.y,pointer_pressed,&display);
            gui_present(&display);
        }
        if (managed) rm_session->end(1);
        if (running) {
            if (count)asm volatile("sti; hlt":::"memory");
            else input->wait();
        }
    }

    gui_close(&display);
    rm_text_host(0);
    return RM_OK;
}
