# P04 · 本地 PART.EXE 与 CCP 历史

作者限定只在模拟环境试验分区，并要求 CCP 保留 100 条命令。以下为本轮实现取舍和验证记录。

## 工作盘

[PART.EXE](../../external/coreutils/part.c) 随 coreutils 安装至 /BIN。运行 make part-lab 可从 lwcnc.img 生成 build/p04/lab.img，已有同名文件时拒绝覆盖。另建副本可用 python3 tests/part_lab.py lwcnc.img build/p04/another.img。旧 base.img 保留 A0 基线，没有 PART 专用标记。

生成器仅在新副本设置 MBR 磁盘签名 P04L。程序核对单设备、签名、256 MiB 容量、原活动卷与 BPB，限制实验表项为 2 至 4，起点按 2048 扇区对齐。标记用于防止选错映像，不能识别虚拟机身份。仅在模拟器使用，Bochs 入口见 [启动修正](02-bochs.md)。QEMU 可加 -snapshot 让退出时丢弃更改。

## 在 CCP 操作

    part list
    part create 2 131072 64
    part create 2 131072 64 --apply
    part format 2 --apply
    part list
    part delete 2 --apply

create 参数依次为主分区槽号、起始 LBA 和整数 MiB。list 输出排他终点和可用间隙。创建时仅写 0x0C 表项，格式化单独执行。所有修改省略 --apply 只做预览。删除只清除表项，重新创建可能看到旧内容。格式化会重建卷元数据，无法靠恢复表项撤销。操作前重读 MBR，写后逐扇区回读，失败时丢弃副本。无掉电回滚。

首版支持 33 至 192 MiB 的 FAT32 数据分区，512 字节每簇，双 FAT，含备份 BPB 和 FSInfo。保留原系统卷。未实现换活动项、扩容、文件迁移、挂载新卷或恢复启动入口。

## CCP

[CCP](../../external/ccp.c) 每个实例在内存中保留最近 100 条非空命令，重复执行也计数。在解析参数前保存整行。↑ 向旧记录移动，↓ 返回较新记录，越过最新记录时恢复草稿。回车才执行，包括含 --apply 的历史命令。关闭会话后清空。

## 结果与交还

- make test-ccp-command 检查 105 条输入后保留最后 100 条。make test-ccp-exec 在 PC 和 Q35 兼容 IDE 的临时盘运行真实 CCP，验证上下键和草稿、分区预览、创建、拒绝越界与重叠、保护槽 1、格式化与删除。宿主 fsck.fat -n 检查删除表项后保留的 64 MiB 卷。
- 另用临时探针保留槽 2。两机型创建的卷均覆盖 [131072,262144)，此前区域除槽 2 外逐字节一致，后方保持全零。将各自 MBR 和新卷放回带正常 GHOST 的实验盘副本，在 PC 重启均观察到 keyboard_owner=1。
- 可交还 P02-C 的证据为模拟盘上的分区边界及卷初始化结果。实际迁移包、最终 MBR 写入者、旧机写能力和独立恢复入口仍待 P02 设计。未在实机操作。
