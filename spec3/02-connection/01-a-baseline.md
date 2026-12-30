# A · 无特权网络基线

作者接受复用现有标准的方向。A 先回答两个可以独立验证的问题。旧驱动能否从普通用户启动的虚拟机中可靠收发和落盘？同一宿主能否给标准客户端提供本地 TCP 入口？AI 在 2026-12-29 复核代码并执行下列实验。两项均通过，来宾 IP 与 TCP 互通留给 B1、B2。

## A0 · 固定环境与对照

从仓库根目录执行。首次检出先运行 `make -j4` 生成基础镜像。已有镜像时先记录版本，避免重建覆盖对照。需要构建链、Python 3、QEMU i386 和 mtools。测试从现有 lwcnc.img 复制临时盘，再替换盘内的测试宿主和程序。

```sh
git rev-parse --short HEAD
id -u
grep '^CapEff:' /proc/self/status
qemu-system-i386 --version
qemu-system-i386 -netdev help
sha256sum lwcnc.img
```

本次代码基线 e501d19，UID 1000，有效能力位全零，QEMU 11.2.0 提供 socket 和 user 两种后端。基础镜像 SHA-256 为 `3f56e4fda39cd25a23e67c0d89f4f4ccdbf84e92d39bf0eb27d3d64432c49269`。该摘要只标识输入镜像，临时盘内的 GHOST.EXE 已替换成[测试宿主](../../tests/netrecv_host.c)。

[旧 lwcon](../../tools/lwcon/lwcon.c) 打开 AF_PACKET 原始套接字时需要额外权限。A1、A2 使用测试端提供的帧通道，A3 使用 QEMU 用户态转发。全程未修改用户组、可执行文件能力或宿主网卡配置。

## A1 · 分开检查驱动和发送端

```sh
make test-net-init
make test-lwcon
```

| 实验 | 判据 | 实测 |
|---|---|---|
| [驱动寄存器模型](../../tests/net_init_test.c) | 初始化、复位失败、持有任务消失、延迟清理和重开符合断言 | 通过，退出码 0 |
| [发送端协议](../../tests/lwcon_test.c) | 2051 字节和空文件逐字节一致，ACK 丢失后原序号重试，NAK 和超时可终止 | 通过。拒绝和超时日志来自负例，以最终 PASS 和退出码为准 |

模型测试用于定位初始化状态机问题。82567LM 真机上的 PHY 接管和实际链路仍需单独验证。

## A2 · 旧 LWFT 端到端回归

```sh
make test-netrecv
```

[测试脚本](../../tests/netrecv_test.py) 依次启动 pc 和 q35，使用 TCG、32 MiB 内存、e1000、MAC 52:54:00:12:34:56。数据从 Python socketpair 经 QEMU socket 后端进入虚拟网卡，再经 RESMAN 中断队列、NETRECV 写入临时 FAT32。反向 ACK 走网卡 TX。QMP 只负责观察任务状态和控制虚拟机。

| 观察点 | 通过条件 | pc | q35 |
|---|---|---|---|
| 空闲与收包 | 100 ms 无包时接收任务保持阻塞，运行计数稳定，整轮网卡中断超过 100 次 | 通过 | 通过 |
| 数据一致性 | 102417 字节、空文件覆盖旧内容并截断，关机后从临时盘读回比较 | 通过 | 通过 |
| 协议异常 | 重复 PUT、DATA、END 可重试，乱序、错误偏移和坏 CRC 被拒绝 | 通过 | 通过 |
| 生命周期 | 阻塞期间终止接收任务，重开后能接收新文件，超时退出 | 通过 | 通过 |

**遗留约束**：坏 CRC 时协议报告失败，脚本仍能读到 BAD.BIN 的内容。C2 应另外验证失败上传是否会暴露半成品或覆盖已有文件。旧测试只保证现有行为。

## A3 · 标准客户端的宿主入口

独立启动暂停的 QEMU。使用 `-S` 排除来宾应用的影响，无需挂盘。先执行 pc，再将 `-machine pc` 换成 `-machine q35`。每次在监视器输入 `info usernet`，记录结果后输入 `quit` 释放端口。

```sh
qemu-system-i386 -S -machine pc -nodefaults -display none -monitor stdio \
  -netdev user,id=n0,hostfwd=tcp:127.0.0.1:18080-10.0.2.15:8080 \
  -device e1000,netdev=n0,mac=52:54:00:12:34:56
```

两种机型均返回以下映射，正常退出。监听限于宿主回环地址。来宾地址是预定转发目标，尚未由 LWOS 配置。

```text
TCP[HOST_FORWARD]  127.0.0.1 18080  →  10.0.2.15 8080
```

A3 证明 QEMU 能建立转发规则。即使宿主 connect 成功，也应等到 B2 收到由来宾处理并返回的唯一测试载荷后，再判定 TCP 双向可用。

## 失败定位

- 本次在受限沙箱内，A2 的 QMP Unix 套接字绑定报告 Operation not permitted，A3 建立转发失败。放到允许本地套接字的环境后，以同一普通 UID 和零有效能力通过。遇到相同情况先检查运行环境。
- 仅 A3 失败时，确认 user 后端存在，检查 18080 是否被占用。可换用另一个回环高端口并记录，保持来宾端口 8080。
- A1 通过而 A2 超时时，按测试宿主阶段、网卡中断、接收任务唤醒、ACK 和盘内文件逐段检查。运行时 NETRECV 独占网卡，B1 的新任务须单独启动。

## 进入 B1

保留 A2 作为独立回归。B1 复用现有 RESMAN 收发、等待和计时接口，先评估标准 TCP/IP 栈适配。使用 user 后端和静态 IPv4，先观察 ARP，再独立配置 UDP 转发，按请求标记和字节内容双向核对回显。记录空闲唤醒、缓存峰值和超时行为。A3 中的 TCP 映射留给 B2。

参考 [QEMU 网络后端](https://www.qemu.org/docs/master/system/devices/net.html) 和 [hostfwd 参数](https://www.qemu.org/docs/master/system/invocation.html)。
