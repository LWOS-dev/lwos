<p align=left>
  <a href="https://lwos.dev/">
    <img alt="LWOS" src="https://lwos.dev/assets/img/wordmark.png" width="70.7%">
  </a>
</p>

# LWOS

一个以内核开发、底层编程和独立程序开发为重心的业余操作系统，外观和操作感受受到 IBM-PC 启发。LWOS 希望为工具、编辑器、实验程序等提供运行环境，并逐步形成开放的软件生态。CNC（计算机数控）是应用方向之一，独立程序和社区软件无需与 CNC 有关。
当前启动链使用 BIOS 获取 E820 内存信息、显示信息，并保留显示模式切换跳板；进入保护模式后，磁盘等运行时服务由项目自己的代码提供。自定义固件属于另一个独立项目，不在本项目范围内。

## 实验与正式版本

`lwos-labo` 是主要实验分支。每次可以选一个子系统，围绕具体的架构问题做原型、验证和取舍。代码可以由人编写、由 AI 生成或共同修改，实验无需区分或追溯这类来源。提交尽量保留能解释设计选择、验证结果和撤回原因的记录。修正已提交的判断时，优先追加提交，避免随意重写历史。

实验的有效成果是有依据地排除错误的架构方向。复盘时写清试过什么、在哪些条件下观察到什么，以及据此排除了哪种方案。即使原型最终撤回，这个结论也值得保留。选用方案时，以实际约束下的工程取舍为准。

`main` 保存正式版本。实验设计和复盘均结题后，由项目作者审查成果，选择值得固化的代码或结论。对于拟纳入的代码，作者根据实际行为、适用条件和验证结果作决定。亲自编写的代码也接受同样的审查。一次实验可以只在 `lwos-labo` 留下结论。

## 2026-10-13 实现快照

以下记录保留当时的实现状态和开发重点。当时的工作集中于把命令行中的 demo 和调试功能迁到 monitor TUI，并厘清 monitor 与 resman 的资源边界。

- **启动链**：MBR → STAGE2 → LOADER；按 `BOOT.INI` 加载 ABI、RESMAN、MONITOR 和字体。monitor 启动时调用 resman 初始化，返回后进入 TUI。
- **monitor TUI**：已有内存读写和内存转储面板，支持地址输入及 BYTE/WORD/DWORD/QWORD 显示。PCI、文件编辑、网络调试等旧命令处理代码仍保留，尚未全部迁入 TUI；旧命令行不是当前启动后的交互入口。
- **resman 基础**：已有 E820 副本、页分配器基础、GDT/256 项 IDT、任务 0 TSS 和 `ltr`；PIC 已重映射，IRQ1 经扫描码队列接入原 ABI 键盘接口。尚无任务创建、切换、PIT 调度和多任务 FPU 管理。
- **磁盘与文件系统**：PIO ATA 已封装为 `BLKDEV`；运行时 FAT32 已有多级短文件名路径、文件读写、簇分配、目录项操作和文件创建。当前限 512 字节扇区、每簇 1 扇区、8.3 短文件名；写入失败不保证原子回滚。文件系统已接入启动挂载，相关操作界面仍在迁移。
- **图形基础**：保留矩形、8×16 字体、后备缓冲和脏矩形代码；鼠标解包和矩形拖动代码也已存在，但尚未形成当前 TUI 下的图形窗口入口。
- **工具与原型**：有 PCI 枚举/BAR 检查、临时网络收帧与内存调试代码，以及 ELF → LWP 初步打包工具。LWP 重定位加载、可靠网络传文件、AHCI 和 DLL 尚未接通；镜像中的 `TEST.EXE` 不代表运行时已能加载执行。

### monitor、resman 与 ABI 的边界

| 层 | 当前掌握的状态或资源 | 尚在过渡的部分 |
|---|---|---|
| **MONITOR**（`app/monitor`） | TUI 面板、焦点和编辑状态；文件系统卷/文件句柄；调试上下文；自身栈。直接绘制 VGA 文本显存 | 启动时先装临时 IDT，resman 接管后保留 monitor 的 1/3/8 号入口；旧 demo 逐项迁入 TUI |
| **RESMAN**（`app/resman`，按 KERN 编译） | 接管后的 GDT/IDT、异常分发、PIC、IRQ1 扫描码队列、任务 0 TSS；内存管理初始化 | 目前借用 monitor 的栈，初始化返回后中断服务继续有效；公开 alloc/free、资源 owner/tag、任务和映像加载服务尚未实现 |
| **ABI / HAL**（`lib/abi`） | 端口 IO、PCI 配置访问、PIO ATA、块设备注册表、控制台/显示模式服务、键盘扫描码解码 | 输入源已可绑定到 resman 队列；设备表仍归 ABI，未实现 spec2 中由 resman 统一绑定和登记设备的方案 |

内存所有权还没有收拢：monitor 与 resman 都链接并初始化同一套固定地址的页分配元数据，旧编辑器又使用 `0x400000` 固定缓冲。迁移界面时需要将这些缓冲与系统分配统一管理。monitor 的调试读写能力不等于它拥有被查看的内存或设备；系统资源的分配、生命周期和中断管理应逐步由 resman 提供服务，monitor 负责操作与展示。

两者及 ABI 目前也都能写文本显存，尚无统一显示仲裁。TUI 是文本模式交互界面，不等于 spec2 中的图形窗口系统。详细代码对照见 [review 中的概览](review/spec2-overview-2026-10-13.md)；设计目标见 [spec2](spec2/00-index.md)。

### 当时的后续方向

先完成 demo 的 TUI 迁移及资源归属整理，再逐步补齐 resman 内存服务、LWP 重定位加载和任务运行。独立编辑器、图形窗口、DLL、可靠网络传文件等仍属于后续工作；spec2 中的里程碑是目标，不能直接当作已完成功能。

## 开源、二次创作与软件生态

LWOS 重视手工编程，也欢迎大家在许可证允许的范围内修改、分发和二次创作。长期目标是形成一个开放的软件生态：开发者可以编写自己喜欢的程序、工具和资源，向社区软件源投稿，让其他用户发现、安装和使用。

[lwos.dev](https://lwos.dev/) 将逐步成为文档、软件目录和社区投稿的入口。软件源与包管理机制目前仍在规划中：先建立投稿规则和软件目录，再随着可执行格式、加载器和依赖机制的完善，加入安装、更新及第三方软件源支持。

### 投稿与质量

软件源计划通过 PR 接收投稿，要求提供源码地址、许可证、维护者、构建方法、兼容的 LWOS ABI 版本及依赖信息。独立软件包应明确自己的许可证；使用或修改本项目代码时，须遵守适用的许可条款。

投稿按软件行为和测试结果审查，涉及实际设备控制的组件还需要专门的验证要求。具体投稿流程、元数据格式和审核标准将在软件源落地时进一步制定。

## 仓库结构
    boot/     MBR + STAGE2（实模式，磁盘保留扇区）
    loader/   LOADER.BIN 与 BOOT.INI
    lib/      库；lib/include 为公开头文件（abi.h 等）
      abi/    ABI.BIN，src/ 与 include/（私有头）分开
    app/      monitor、test1，以及按 KERN 编译的 resman
    build/    中间产物（.o/.d），bin/ 为成品
    fsroot/ 用于构建FAT32的暂用目录
    tools/  宿主机侧实用工具
    report/ 历史评审笔记
    review/ 当前实现与 spec2 的对照概览
    SPEC/   旧版规格存档
    spec2/  v2 规格书
    site/   lwos.dev 站点（Astro，独立于 OS 构建，见 site/README.md）

## 构建与运行

当前 makefile 使用：

- Unix 类环境、GNU Make、Python 3
- NASM、GCC（支持 `-m32`，含 32 位 libgcc）、GNU binutils（`ld`、`objcopy`）
- `dosfstools`（`mkfs.fat`）和 `mtools`（`mcopy`），以及 `dd`、`truncate` 等命令
- Bochs：`make run` 使用仓库中的 `bochsrc` 启动

```sh
make        # 构建 lwcnc.img 和编译命令索引
make release   # 生成正式 TTY0-CCP 磁盘镜像、校验文件和宿主端 lwcon
make test-release  # QEMU PC/Q35 验证正式镜像启动及网络收发
make run    # 构建镜像并用 Bochs 启动
make run-tty   # Bochs 直接启动全屏 TTY0 和 CCP，不加载 GHOST
make run-connection  # QEMU 回环网络实验，TTY0 + Sessions + NETWORK
make test-connection # IPv4、UDP/TCP 回显、FTP 和 FAT 回读
make run-sessions  # P05 实验盘，QEMU 快照模式启动 TTY0，按需启动 GHOST
make test-sessions # 主机状态测试及 PC、Q35 会话切换与故障回退
make run-part  # Bochs 分区实验，首次创建 256 MiB 工作盘，后续保留更改
make run-layout  # Bochs 三区模拟盘，系统卷、DATA、RECOVERY，另留 48 MiB
```

[Connection 实验镜像](spec3/02-connection/02-ipv4.md) 通过 QEMU 将来宾被动 FTP 转发到本机。在 CCP 用 `service list` 确认 NETWORK READY 后，宿主执行 `curl --user anonymous:lwos ftp://127.0.0.1:2121/`。匿名明文服务仅用于隔离实验。该配置独占网卡，正式版继续使用 NETRECV。

[P05 实验镜像](spec3/P05-Sessions/01-implementation.md) 单独构建到 `build/sessions/system.img`。从 CCP 执行 `ghost --session 1`，用 `sessions` 查看状态。READY 后 Alt+2 进入 GHOST，Alt+1 返回 TTY0。也可在没有桌面运行时执行 `ghost --session 0` 覆盖当前 TTY，点击桌面空白处再按 Esc 退出并恢复 TTY。QEMU 快照模式退出后丢弃盘上修改。

正式镜像为 `build/release/lwcnc-tty.img`，采用 MBR 和单个 FAT32 系统卷。写入整盘设备的起点，覆盖前 131040 个扇区，包括原分区表和系统卷。写入前备份原盘并在 `build/release` 中执行 `sha256sum -c SHA256SUMS`。镜像开机进入 TTY0-CCP，未打包 GHOST 和 FLASH，BOOT.INI 不执行刷写。退出 CCP 后返回 MONITOR。

在 CCP 执行 `netrecv -d` 检查网卡，执行 `netrecv /RECEIVED.BIN` 等待接收。宿主端使用 `build/tools/lwcon IFACE put FILE`，将 IFACE 替换为实际网卡名。详见[网络工具说明](external/coreutils/README.md#netrecv通过裸以太网接收文件)。

[TTY0 全屏实验](spec3/P01-ServiceFramework/08-tty0.md) 使用黑底白字无边框的 CCP，输入 `exit` 或在提示符按 Esc 返回 MONITOR。

正式盘可用 `part list` 只读查看主分区和 FAT32 卷标。旧版正式盘可将 `build/release/PART.EXE` 通过 `netrecv /BIN/PART.EXE` 更新。分区写操作仍要求 P04L 标记及实验盘布局。

分区实验可参考 [新建 FAT32 卷操作流程](spec3/P04-PartitionManager/04-volume.md)。

镜像为 MBR + FAT32，构建时使用 512 字节扇区、每簇 1 扇区。`fsroot/` 是镜像暂存目录；`resources/` 的文件递归打包到镜像 `/RES/`。`tools/mkfat` 保留作实验代码，不是当前镜像制作路径。QEMU 也用于仓库的部分测试脚本，但 `make run` 不会自动选择 QEMU。

## SMCE（Symbolic Machine Code Editor）

SMCE 是用于机器码符号化表达和可读性说明的工具，不作为今后大型项目构建使用的编译器。
命令为 `smce FILE -o OUTPUT`，输出原始机器码。采用 AT&T 语法子集：
`源, 目标`、`%` 寄存器、`$` 立即数、`movb/movw/movl`、`label:`，
以及 `.byte/.word/.long/.org`。当前支持 `mov`、`nop` 和固定近跳转 `jmp`。
例如 `movl $0x12345678, %eax`；语法说明见 `resources/smce.txt`，示例见 `resources/a.s`。
源码位于 `external/smce.c`，构建产物为 `bin/external/smce.exe`，
安装到系统镜像的 `/BIN/SMCE.EXE`；`make test-smce` 运行对应回归测试。

## 许可证

本项目以 **GNU General Public License v3.0**（`GPL-3.0-only`，仅第 3 版）发布，完整条款见 [LICENSE](LICENSE)——该文件是 gnu.org 官方文本的逐字节副本，未做任何改动，版权声明因此写在这里。

    Copyright (C) 2026 LWOS-dev

    本程序是自由软件：你可以依据自由软件基金会发布的 GNU 通用公共许可证第 3 版
    重新分发和/或修改它。本程序按"原样"分发，不提供任何担保。

    SPDX-License-Identifier: GPL-3.0-only
