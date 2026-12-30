# spec3 · 专题索引

[从 S3-02-01 查看依赖分支、技术前提和返回条件](02-connection/dependencies.md)

[P04 本地分区实验](P04-PartitionManager/01-part.md) 已通过，结果交还 [P02-C](P02-Flasher/00-index.md)。FLASH II 暂缓。

各专题按立项顺序编号，目录采用 `01-multiwindow`、`02-<主题名>` 等形式。专题内独立编排里程碑，后续实验、设计决定和验收结果按发生顺序记入对应专题，并注明关联的里程碑。

| 编号 | 专题 | 目标 |
|---|---|---|
| 01 | [GHOST 多窗口](01-multiwindow/00-index.md) | 在同一桌面操作两个独立的 CCP 文本窗口。已验收。 |
| 02 | [Connection](02-connection/00-index.md) | A 基线已通过，B1 前暂停。待 P01 验证后台服务启动后恢复。 |

## Patch 记录

P 表示 Patch，独立编号。遇到影响多个专题的共同问题时，记录触发原因、原专题暂停点、最小验证和恢复条件。结题时回到原专题，复核这次插入是否减少了重复工作。

| 编号 | 触发专题 | 目标与状态 |
|---|---|---|
| [P01 · ServiceFramework](P01-ServiceFramework/00-index.md) | 02 · Connection | 验证后台服务按依赖启动、就绪与失败隔离。A3.1 暂停，等待更新实验。 |
| [P02 · Flasher](P02-Flasher/00-index.md) | P01 · A3.1 | 旧布局离线刷写已通过临时盘实验，分区与恢复区待验证。 |
| [P03 · MKFAT](P03-MKFAT/00-index.md) | P02 · Flasher | 把 FAT32 文件移动到卷末尾的连续簇，原型已验证。 |
| [P04 · PartitionManager](P04-PartitionManager/00-index.md) | P02 · Flasher | 仅在模拟盘预留空间测试分区操作。 |

## 公共待处理项目

[硬属性与软属性、任务回收、本地与公共内存](../spec3index.md)跨越多个专题，在公共清单中跟踪。
