# 多窗口管理器改造方案

项目已有多任务和按窗口分发事件的基础；需要将 GHOST 从只管理一个 CCP 窗口，改为管理窗口列表。

当前单窗口状态位于 external/ghost.c (external/ghost.c)，包括：

static GUI_TEXT_WINDOW ccp_window = {16, 48, 0};
static DWORD ccp_id;
static DWORD focus_window;
static RM_TEXT_SNAPSHOT snapshot;

资源管理器已提供每个窗口独立的 window_id、事件队列和文本快照，因此主要改动集中在 external/ghost.c。

## 1. 定义窗口记录和窗口数组

#define WM_MAX_WINDOWS 16

typedef struct {
    int used;
    DWORD task_id;
    DWORD window_id;
    GUI_TEXT_WINDOW view;
    RM_TEXT_SNAPSHOT snapshot;
} WM_WINDOW;

static WM_WINDOW windows[WM_MAX_WINDOWS];

/* zorder[0] 最底层，最后一项最顶层 */
static int zorder[WM_MAX_WINDOWS];
static int window_count;
static DWORD focus_window;

字段含义：

| 字段 | 用途 |
|---|---|
| task_id | 结束与回收应用任务 |
| window_id | 发送键盘、焦点事件 |
| view | 记录窗口位置和标题 |
| snapshot | 保存应用的文本画面 |
| zorder | 管理窗口遮挡顺序 |

task_id 和 window_id 不能混用。

## 2. 封装应用启动

将原来的：

lw_app_launch(lw_blk_get(0), "/CCP.EXE", 0, &ccp_id);

替换为：

int wm_launch(PCSTR path);

该函数执行以下工作：

1. 查找空闲的 windows 槽位。
2. 调用 lw_app_launch() 启动应用。
3. 用 rm_text_snapshot() 遍历快照，查找 task_id 对应的窗口。
4. 保存窗口的 window_id 和初始坐标。
5. 将窗口加入 zorder 顶层。
6. 调用 set_focus() 使新窗口获得焦点。

可用递增偏移避免新窗口完全重叠：

window->view.x = 16 + window_count * 24;
window->view.y = 48 + window_count * 24;

坐标应限制在屏幕显示区域内。

## 3. 刷新所有窗口状态

把单窗口的 update_window() 改为：

void wm_update_all(void);

它遍历全部窗口，并更新各窗口的快照：

for (int i = 0; i < WM_MAX_WINDOWS; i++) {
    if (!windows[i].used) continue;

    for (DWORD slot = 0; slot < 32; slot++) {
        RM_TEXT_SNAPSHOT snap;

        if (rm_text_snapshot(slot, &snap) == RM_OK &&
            snap.task_id == windows[i].task_id) {
            windows[i].snapshot = snap;
            windows[i].window_id = snap.window_id;
            break;
        }
    }
}

应用进入 TASK_DEAD 后，可以保留最后一帧内容，直到用户主动关闭窗口。

## 4. 按层级重绘桌面

窗口重叠时，关闭、移动或置顶都会影响底层内容。因此第一版应每帧完整重绘：

void wm_draw_all(void)
{
    gui_draw_desktop_c();

    for (int i = 0; i < window_count; i++) {
        WM_WINDOW *window = &windows[zorder[i]];

        window->view.caption = window->snapshot.caption;

        gui_draw_text_window(
            &window->view,
            &window->snapshot,
            focus_window == window->window_id
        );
    }
}

最后再绘制鼠标并提交显示：

gui_draw_pointer(pos.x, pos.y, pointer_pressed, &display);
gui_present(&display);

不建议关闭窗口后直接调用 gui_erase_text_window()，因为它会抹掉下层窗口已绘制的内容。

## 5. 鼠标点击：从顶层向下命中

鼠标点击时，应逆序遍历 zorder：

int wm_hit_test(int x, int y)
{
    for (int i = window_count - 1; i >= 0; i--) {
        int index = zorder[i];
        WM_WINDOW *window = &windows[index];

        if (gui_text_window_contains(&window->view, x, y))
            return index;
    }

    return -1;
}

找到窗口后：

1. 调用 set_focus(window->window_id)。
2. 将该窗口移到 zorder 最后。
3. 下一帧完整重绘。

已退出但尚未关闭的窗口也应参与命中，防止点击穿透到其后方窗口。

## 6. 键盘事件发送给焦点窗口

现有事件机制可以继续使用：

LW_WINDOW_EVENT event = { LW_WINDOW_KEY, key };
rm_window_send(focus_window, &event);

焦点切换逻辑保持原有语义：

static void set_focus(DWORD window)
{
    if (focus_window == window) return;

    LW_WINDOW_EVENT event = { LW_WINDOW_FOCUS, 0 };

    if (focus_window)
        rm_window_send(focus_window, &event);

    focus_window = 0;

    if (window) {
        event.value = 1;

        if (rm_window_send(window, &event) == RM_OK)
            focus_window = window;
    }
}

窗口管理器快捷键应在将按键转发给焦点窗口前处理；否则焦点窗口会抢先收到如 Esc、关闭窗口或启动程序等全局快捷键。

## 7. 按窗口关闭和回收任务

把 close_demo() 改成：

int wm_close(int index);

关闭流程：

1. 若目标窗口有焦点，先执行 set_focus(0)。
2. 调用 rm_task_kill(task_id)。
3. 调用 rm_task_reap(task_id, &code)。
4. 从 zorder 删除该窗口。
5. 清空窗口槽位。
6. 为顶层存活窗口设置焦点。

如果任务尚不能回收，保留窗口记录，不应直接丢弃 task_id。

## 第一版建议功能

- 支持同时启动多个 CCP。
- 点击窗口可切换焦点并置顶。
- 键盘输入只交给焦点窗口。
- 支持关闭指定窗口。
- 窗口遮挡时正确重绘。

完成这些后，再实现标题栏拖动、关闭按钮、最小化、局部重绘和窗口大小调整。