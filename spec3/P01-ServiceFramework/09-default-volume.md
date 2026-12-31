# P01-A3.1 / A3.2 · 运行时默认卷与分区范围

[专题](00-index.md) · [原验收条件](02-a3-vfs.md) · [分区实验](../P04-PartitionManager/00-index.md)

第一阶段按显式配置完成。[P01-B/C](10-services.md) 已通过模拟验证，A3.3 之后的接口与挂载规划留给 [S3-03](../03-structure/00-index.md)。

## 选择规则

[ABI 配置](../../lib/abi/include/volume_config.h) 在构建时指定运行时块设备登记下标和 MBR 槽。ABI.BIN 通过追加的版本标记和只读配置向各映像提供同一选择。默认值为设备 0、槽 0（表中第一个 FAT32 项），兼容旧 ABI。槽 1–4 精确选择主分区。指定设备缺失、指定分区不匹配或 BPB 无效时返回错误，不改用其他卷。

[默认入口](../../lib/include/default_volume.h) 供 MONITOR、RESMAN、TTY、GHOST、CCP 和文件工具使用。df 和 fsck 的槽参数只覆盖分区选择。显式设备调用仍可用 fs_mount 选择首个 FAT32，或用 fs_mount_partition 指定槽。fs_mount_range 独立接收起点和扇区数，校验磁盘边界、32 位 LBA 范围和 BPB 卷长。应用装载也可显式传入设备和槽。

## 启动与在线修改边界

STAGE2 使用 BIOS DL 和固定 PART_LBA 读取引导文件。运行时设备按驱动登记顺序编号，两者没有可靠的自动映射。双盘环境须核对配置，不能把 DL 当作登记下标。改运行时配置不会改变固件引导盘、活动项或 STAGE2 的读取位置。AHCI 驱动和自动身份匹配仍待解决。

PART、MKFAT 保留原有单盘检查。正式盘可用 part list 查看，写分区表仍限 P04L 实验盘。重新挂卷时会读取当前 MBR，已挂载的 FS_VOLUME 保留原几何参数。当前没有系统级在用范围登记、排他更新、缓存失效和重新挂载协议，不能在线移动或缩放使用中的卷。

## 验证

- make test-fs 使用两个模拟设备，每盘两个分区，同一路径 /ID 分别读回 A、B、C、D。覆盖旧 ABI、指定设备缺失、空槽、BPB 超界、磁盘越界与 32 位地址回绕。
- make test-ccp-exec 验证 PC、Q35 上的 CCP 与实验盘分区操作。make test-release 验证两种机型的默认 TTY0、网络传输和文件回读。
- 双盘选择由主机模拟块设备验证。未验证双盘固件自动映射，未修改实机磁盘。
