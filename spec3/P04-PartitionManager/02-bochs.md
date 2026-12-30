# Bochs 启动回归

用户报告 Bochs 启动失败。原日志在进入保护模式后连续三次报告 INT 13h AH=42h error 01，停在 LOADER 的 disk_read_checked。调试器读到 DAP 的目标 LBA 为 4066，对应旧卷根目录起点。普通盘 130 × 16 × 63 正好是 131040 扇区。

Bochs 的 BIOS 数据区 0x40E 保存段值 0x9FC0。原 STAGE2 在 0xA0000 设置向下增长的栈，因此 LOADER 会写入 EBDA。把栈顶移到 0x80000 后，在旧映像副本上只替换一个变化字节即可越过失败点。此固定地址针对现有低内存布局，未覆盖所有固件。既有旧盘仅替换 LOADER 文件无法改变 STAGE2 里的栈设置。

| 入口 | 映像 | CHS |
|---|---|---|
| make run | lwcnc.img | 130 × 16 × 63 |
| make run-part | build/p04/lab.img | 1024 × 16 × 32 |

分区实验仍限模拟器。实验盘首次由当前普通镜像生成，之后保留写入，构建不会自动同步新文件。A0 的 base.img 仅作旧基线。Bochs 实验日志在 build/p04/bochs.log。若已有历史工作盘，应先备份再另建副本。

在隔离 Xvfb 下用 Bochs 调试器验证普通盘和实验盘副本。GHOST 接管后 keyboard_owner 为 1，再运行 1200 万条指令，归属仍为 1，ghost_autoload_result 为 0。另通过 QEMU 的 loader_fat_test.py。此次验证覆盖启动，分区写入回归见[原 QEMU 记录](01-part.md)。
