# 05 · PCI 设备登记

作者要求设备与文件目录独立，发现阶段按名称、持久 ID 和职能展示，另列开关状态。设备发现独立于旧机分区迁移推进。

## 使用与身份

普通构建盘运行 make run，在 CCP 执行 dev 或 dev list 查看清单，执行 dev status 查看开关。需要新版 /RESMAN.BIN 和 /BIN/DEV.EXE，RESMAN 在启动时加载。单独替换命令后，旧服务表会被拒绝。已有 P04 工作盘保留，未自动改写。

[RESMAN](../../app/resman/src/device.c) 在首次启动 GHOST 之前登记单个 PCI 段上的功能，最多 512 条，超限报告清单不完整。RESMAN v2 在表尾追加 rm_device，调用者取得值副本。普通查询复用启动快照，状态查询重新核验型号并读当前寄存器。网卡驱动复用登记表选取候选项，再检查 BAR 与 IRQ。monitor 原诊断和启动前磁盘探测仍独立。

[DEV](../../external/coreutils/dev.c) 将厂商、设备、子系统原始双字和总线地址 BDF 组合成固定拓扑下可复现的 ID。桥设备不按普通端点读取子系统字段。换槽、总线重编号可能改变 ID，同槽同型号替换可能沿用旧值。它不能充当介质序列号或自动刷盘依据。型号未收录时显示 PCI，职能未识别时保留类码。

## 开关状态实测

IO、MEM、BM 分别表示端口解码、内存解码和总线主控许可。BM 不能证明 DMA 正在运行。POWER 读取电源管理能力中的 D0 至 D3，缺失或不可读时为 unknown。身份不匹配显示 unavailable。命令只读，不更改开关。

### PC

| 名称 | 固定拓扑 ID | 职能 | IO | MEM | BM | POWER |
|---|---|---|---|---|---|---|
| Intel 440FX | 8086:1237-11001AF4@00:00.0 | Host bridge | ON | ON | OFF | unknown |
| Intel PIIX3 | 8086:7000-11001AF4@00:01.0 | ISA bridge | ON | ON | OFF | unknown |
| PIIX3 IDE | 8086:7010-11001AF4@00:01.1 | IDE storage | ON | ON | OFF | unknown |
| PIIX4 PM | 8086:7113-11001AF4@00:01.3 | Other bridge | ON | ON | OFF | unknown |
| Standard VGA | 1234:1111-11001AF4@00:02.0 | VGA display | ON | ON | OFF | unknown |
| Intel 82540EM | 8086:100E-11001AF4@00:03.0 | Ethernet | ON | ON | OFF | unknown |

### Q35（兼容 IDE）

| 名称 | 固定拓扑 ID | 职能 | IO | MEM | BM | POWER |
|---|---|---|---|---|---|---|
| Intel Q35 | 8086:29C0-11001AF4@00:00.0 | Host bridge | ON | ON | OFF | unknown |
| Standard VGA | 1234:1111-11001AF4@00:01.0 | VGA display | ON | ON | OFF | unknown |
| PIIX3 IDE | 8086:7010-11001AF4@00:02.0 | IDE storage | ON | ON | OFF | unknown |
| Intel 82540EM | 8086:100E-11001AF4@00:03.0 | Ethernet | ON | ON | OFF | unknown |
| ICH9 LPC | 8086:2918-11001AF4@00:1F.0 | ISA bridge | ON | ON | OFF | unknown |
| ICH9 SATA | 8086:2922-11001AF4@00:1F.2 | SATA AHCI | ON | ON | ON | unknown |
| ICH9 SMBus | 8086:2930-11001AF4@00:1F.3 | SMBus | ON | ON | OFF | unknown |

两种 QEMU 配置均加入一块 e1000，重复启动的清单和状态一致。发现 AHCI 不能推导出运行时已接管其磁盘。未作真机验证。

## 回归

- make test-device 验证多功能设备、相同型号不同功能号、缓存查询、开关变化、D3、能力链循环、设备失联与容量上限。
- make test-ccp-exec 在 PC、Q35 测试真实命令入口。上表来自另加 e1000 的临时 CCP 探针。
- make test-net-init 与 make test-netrecv 通过。PC、Q35 均覆盖传输、重复包、超时和退出重开。

下一步见 [TTY 虚拟设备评估](06-tty.md)。
