# S3-02-01 起的依赖分支网络

[专题索引](../00-index.md) · 2026-12-30 · 根据各专题记录整理。S3-02-01 指 [Connection 的第 01 份记录](01-a-baseline.md)，对应 A 阶段。下文用 02-B1 等标记里程碑。P 编号表示立项次序。

**[P01-B/C](../P01-ServiceFramework/10-services.md) 已通过模拟验证，[P01-D 已交还，B1–C2 模拟验证通过](02-ipv4.md)。** 下文保留原暂停路径。 P04 的布局证据保留给 P02-C。设备发现不依赖实机迁移。[TTY 评估](../P01-ServiceFramework/06-tty.md) 关联 02-D2。

## 1 · 从网络实验追到分区管理

箭头从提出问题的工作指向为它插入的工作。缩进表示问题来源，完成后沿原路返回。

```text
S3-02-01   A 无特权网络基线通过
└─ 02-B1   网络常驻任务由谁启动，怎样报告就绪？
   └─ P01  ServiceFramework
      ├─ A1 启动资源与交接，已有启动回归
      ├─ A2 基础 IPC 已验证
      ├─ A3 文件系统管理
      │  └─ A3.1 默认卷选择暂停
      │     ├─ 03 启动盘身份、BOOT 空间评估
      │     └─ 04 MBR、映像与选区交接设计
      │        └─ P02 Flasher，旧机如何迁移？
      │           ├─ A 旧 STAGE2 首次部署，待解决
      │           ├─ B 网络传送联验，待验证
      │           │  └─ P03 MKFAT，卷尾暂存原型已交还
      │           ├─ C 分区迁移，待验证
      │           │  └─ P04 PartitionManager，本地原型已验证
      │           └─ D 中断恢复，待验证
      └─ B 就绪顺序 → C 失败隔离 → D 交还 Connection
```

[P03](../P03-MKFAT/00-index.md) 与 [P04](../P04-PartitionManager/00-index.md) 属于 P02 的两个分支。P03 解决文件放在哪里，P04 解决哪些区域归谁使用。实机只读预览给出的两个排他 LBA 为 131040 和 488397168。前者决定旧卷内的暂存上限，后者用于规划整盘。不能把差额直接当作可写空间。

## 2 · 哪些工作可以同时推进

下图箭头从前提指向使用它的工作。实线表示功能或验收需要，虚线表示当前选择的开发顺序。多个实线输入需要共同满足。

```mermaid
flowchart TD
  old["lwcon 与 NETRECV"] --> hot["日常热更新，直接替换普通文件"]
  old --> transfer["P02-B 磁盘迁移载荷传送与暂存"]
  stage["P03 卷尾连续文件"] --> transfer
  sim["P04-A0 可启动模拟盘副本"] --> part["P04-A 只读盘点"] --> plan["P04-B1 布局预览"]
  plan --> trial["P04-B2 临时盘提交"]
  trial --> init["P04-C 卷初始化"]
  init --> hand["P04-D 布局交还"]
  plan --> contract["确定载荷、保留范围与最终 MBR 写入者"]
  contract --> transfer
  contract --> recovery["独立恢复入口与持久记录"]
  deploy["P02-A 旧机取得写能力"] --> migration["P02-C 旧机迁移验收"]
  transfer --> migration
  hand --> migration
  migration --> fault["P02-D 中断恢复验收"]
  recovery --> fault
  fault -.-> volume["P01-A3.1 恢复默认卷工作"]
  volume --> vfs["A3.2 至 A3.4 最小只读 VFS"]
  vfs -.-> ready["P01-B 服务就绪"]
  ipc["P01-A1 启动交接与 A2 IPC"] --> ready
  ready --> isolation["P01-C 失败隔离"]
  isolation --> back["P01-D 交还网络专题"]
  ready --> files["A3.5 文件管理服务至 A3.8"]
  vfs --> files
  back -.-> net["02-B1 网络栈"]
  base["S3-02-01 基线"] --> net
```

- **避免网络循环依赖。** P02-B 复用现有传送路径，不等待新 FTP 或 SSH。旧 NETRECV 和未来网络任务独占同一网卡，联验应分次运行。
- **避免启动循环依赖。** P04 仅在 QEMU 副本上验证布局，新增分区限制在生成时预留的未分区空间。若迁移要改变启动卷起点或活动项，须提前抽取 [A3.1 的选区交接](../P01-ServiceFramework/04-a31-image.md) 做验证。保留旧卷起点可先缩小实验范围。
- **避免覆盖刚生成的分区表。** [FLASH 第一版](../P02-Flasher/01-flash.md) 依赖新版 STAGE2，要求卷尾与盘尾一致，启用时拒绝额外分区，最后还会写 LBA 0。P04-B1 和 P02-C 必须先约定最终 MBR 由谁提交。P02-A 和恢复入口设计可与盘点并行，FLASH II 暂缓。
- **限制 VFS 分支长度。** [A3.4](../P01-ServiceFramework/02-a3-vfs.md) 的双后端读取是建议暂停点。A3.5 反过来需要服务就绪通知。完整可写 VFS、全盘大卷支持和[公共待处理项目](../00-index.md#公共问题集)均未列为 B1 的统一前置条件。

## 3 · 返回时核对什么

| 从哪里返回 | 恢复位置 | 交还证据 |
|---|---|---|
| P03 → P02 | B，已部分验证 | 临时盘路径读取和连续 LBA 读回一致。实机仅预览，真实网络传送仍待联验 |
| P04 → [P02](../P02-Flasher/00-index.md) | C | 临时盘上核对分区范围、保留区、载荷大小和恢复入口依赖，旧系统仍能启动 |
| P02 → [P01](../P01-ServiceFramework/00-index.md) | A3.1 | 从旧机部署、传送、迁移到新系统启动，再验证中断后独立恢复。带回实际启动卷身份和布局 |
| P01 → [Connection](00-index.md) | B1 | 验证依赖顺序、就绪和失败隔离，换入网络任务，分次复跑网络 A2、A3 |

## 4 · 回到 Connection 后的分叉

```mermaid
flowchart LR
  ip["B1 IPv4、ARP、UDP"] --> tcp["B2 TCP 回显"]
  tcp --> ftp["C1 FTP 读取"] --> upload["C2 FTP 上传"]
  tcp --> ssh["D1 SSH 互通"] --> shell["D2 远程 CCP"]
  tcp --> view["E1 只读桌面"]
  ghost["S3-01 GHOST 画面来源"] --> view
  view --> input["E2 远程操作"]
  ssh --> input
```

B2 通过后可分别推进文件、终端和桌面。FTP 需要受限文件目录，SSH 需要主机身份与认证，远程操作需要画面和授权两条分支汇合。S3-01 已验收多窗口，画面采集仍需在 E1 验证。
