# P02 · FLASH 第一版

作者确定先从旧卷完成迁移，等分区成功后再做 FLASH II，文件名仍为 FLASH.EXE。以下是本轮实现与实验记录。

## 从文件交接到扇区

盘尾只能说明终点。MKFAT 从 /UPDATE.IMG 目录项取得字节数和首簇，要求非空且按 512 字节对齐。令 D 为磁盘扇区总数，N 为文件扇区数。首簇换算出的绝对 LBA 必须等于 D−N。源区为 [D−N,D)，最后一扇区为 D−1。目标为 [0,N)，要求 2N ≤ D。第一版只接受当前单活动分区、卷尾与盘尾重合的布局。

实现选择单独的 /FLASH.REQ，避免改写程序或给映像添加尾标。格式见 lib/include/flash.h。一个扇区保存 WLF1、绝对起点、字节数、盘容量、映像、旧 MBR、卷引导扇区及 FLASH.EXE 的 CRC32、请求位置和自身校验。CRC32 用于发现误传和变化，不能认证来源或唯一识别克隆盘。

BOOT.INI 的 [F] 在 RESMAN 之前运行。无请求或禁用时继续启动。LOADER 复查目录长度、卷边界、连续 FAT 链与程序校验，将 FLASH.EXE 临时放到 0x180000。此后 FLASH 只用 BIOS 和内存中的记录，逐扇区预读校验整个文件。预检拒绝时可继续旧系统启动，未消费的请求应手动撤销。

旧 FAT 可能在刷写中消失，因此预检通过后先清零并回读请求，再写入 LBA 1 至 N−1，每扇区回读比较，复核 CRC 后最后写入缓存的首扇区。成功显示 FLASH OK - RESTART COMPUTER 并停机。新映像自身也应禁用更新。进入写入后遇错停机，断电仍可能破坏启动链，最后写 MBR 无法保证回滚。

## 临时盘复现

仅使用可丢弃的构建盘副本。旧 STAGE2 只有读入口，单靠 netrecv 替换普通文件无法获得写能力。需先部署含 BIOS AH=43h 写入口的新 STAGE2 和配套 LOADER、BOOT.INI、FLASH.EXE、MKFAT。

在空目录运行 python3 /仓库路径/tests/flash_dummy.py，将生成的 UPDATE.IMG 复制到卷根目录。在 CCP 执行以下命令。

    mkfat /UPDATE.IMG
    mkfat --move /UPDATE.IMG
    mkfat --arm c6f2082e

最后一行的 CRC 仅适用于该 dummy。重启前可用 mkfat --off 撤销。成功停机后关闭虚拟机，用 python3 tests/flash_dummy.py 临时盘路径 比较盘首和盘尾。再次启动应在左上角看到 P。

本轮 QEMU PC 和 Q35 均在 32 MiB 内存下通过。D=131040，N=129，源起点 130911，盘首 66048 字节与原文件一致，二次启动显示 P。Q35 在 CCP 暂存时使用兼容 IDE，刷写时使用原生 AHCI 的 BIOS 接口。PC 分别清零请求、翻转源末字节，均返回正常键盘宿主且整盘内容未变。

本次 dummy 未创建新分区。下一步需独立验证新 MBR、系统卷及恢复卷的边界和启动入口。FLASH II 再从恢复卷定位源，届时不能继续假设系统卷末端就是磁盘末端。
