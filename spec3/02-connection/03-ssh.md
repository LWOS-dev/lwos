# S3-02 D1–D2 · SSH 与远程 CCP

本期实验止于标准 OpenSSH 客户端进入独立 CCP。实现位于 [external/ssh](../../external/ssh/)，只在专用镜像启用。保留原 [IPv4 与 FTP](02-ipv4.md) 目标。后续由作者对照 main 选择回移内容。

## 复现

项目根目录执行 `make test-ssh`，或用 `make run-ssh` 启动带本地画面的 QEMU 快照。在另一终端执行

```sh
ssh -F /dev/null -o IdentitiesOnly=yes -o IdentityAgent=none \
    -o StrictHostKeyChecking=yes -o UserKnownHostsFile=build/ssh/keys/known_hosts \
    -i build/ssh/keys/admin -p 2222 admin@127.0.0.1
```

交互登录后试用 `pwd`、`cd /SHARE`、`ls`、`sessions` 和 `exit`。非交互请求只支持在上述 SSH 命令末尾追加 `lwos-version`。FTP 用同一回环地址和端口 2121。构建需要 curl、sha256sum、tar、OpenSSL、ssh-keygen 以及原 Connection 工具链。首次构建由 [fetch.sh](../../external/ssh/fetch.sh) 下载固定版本并核对 SHA256。离线可预放原始归档到 build/ssh/ssh.tar.gz 和 build/ssh/ssl.tar.gz。

[镜像脚本](../../external/ssh/image.sh) 首次为本地实验生成两对 Ed25519 密钥。重建沿用 build/ssh/keys，make clean 会删除它们。admin 是无口令测试私钥，只留宿主。镜像内 /SSH/HOST.KEY 为主机私钥 DER，/SSH/ADMIN.PUB 为 SSH 公钥二进制 blob。不要分发含私钥的镜像、把构建目录当作实机密钥备份或通过匿名 FTP 配置授权。实机需单独生成密钥、可信本地安装和带外核对主机指纹。未经实机验证。

## 实际实现及限制

- 固定 [wolfSSH 1.7.0](https://github.com/wolfSSL/wolfssh/releases/tag/v1.7.0-stable) 和 [wolfSSL 5.9.6](https://github.com/wolfSSL/wolfssl/releases/tag/v5.9.6-stable) 的 wolfCrypt。采用上游 GPLv3 许可路径，分发时须保留许可和对应源码。实测 OpenSSH 协商 curve25519-sha256、ssh-ed25519 和 aes128-gcm@openssh.com。未启用混合后量子交换，新版客户端可能提示警告。
- [传输适配](../../external/ssh/transport.c) 先检查 CPUID.RDRAND，每个字最多尝试十次，失败不替换为时钟种子。QEMU TCG 使用 -cpu max。未接入 virtio-rng。无 RDRAND 的旧机器当前无法启用 SSH。混合模式中 SSH 初始化失败保留 FTP，NETWORK READY 不能单独证明 2222 已打开。
- `make ssh-image` 在 build/ssh/system.img 中配套安装 bin/resman-ssh.bin → /RESMAN.BIN、bin/ssh.exe → /NETWORK.EXE、bin/rccp.exe → /RCCP.EXE、密钥及 /NET.CFG。配置第四字段 SSH 单独开启 2222，FTP+SSH 同时开放匿名 FTP 和回显，后者仅限隔离实验。原有 FTP、ECHO 模式不启用 SSH。换回旧版须同时恢复原 RESMAN、NETWORK 和配置。
- [服务端](../../external/ssh/server.c) 仅一个 admin 公钥会话。握手等待上限 15 秒，输入空闲等待上限 5 分钟。按申请字节限制库堆为 1 MiB，实际页分配另计。SSH 与 FTP 共享 NETWORK 的 lwIP 循环，等待终端输入和 TCP 可写时继续处理其他网络包。同步前台程序或密码计算耗时仍会影响网络延迟。
- [RESMAN](../../app/resman/src/image.c) 仅在 SSH 构建中允许已就绪的 NETWORK 任务以句柄零同步借用远程字符流。本地 TTY0 仍由原任务持有。[RCCP](../../external/ccp.c) 和本地 CCP 共用源码，每次连接单独装载，断线卸载。内建命令可用，外部程序仅放行固定 /BIN 下的 ls、df，防止从匿名上传目录执行文件。支持回显、退格、上下历史、换行、Ctrl+D 和终端尺寸回调，未实现任意光标定位和全屏应用。未提供 SFTP、任意 exec 或端口转发。
- [互通测试](../../tests/ssh_test.py) 覆盖 PC、Q35、错误主机信任及用户密钥、未授权命令、断线重连、频繁换钥、并发 FTP 上传下载、本地启动 GHOST 后 Alt+2/Alt+1 切换、无 RDRAND 降级。尚未做完整密码库自测、长期内存峰值及资源耗尽验证。FAT 缺少本地私钥访问隔离，远程命令白名单不构成通用进程沙箱。

## 初始设计与验收计划

以下保留 D1、D2 分阶段目标，实际完成范围以上文为准。

## 选型

优先验证 [wolfSSH](https://github.com/wolfSSL/wolfssh) 服务端和 wolfCrypt。由库处理 SSH 报文、协商、签名验证、密钥更新和通道。LWOS 负责字节流、资源限制、设备身份和授权策略。上游 [ssh.h](https://github.com/wolfSSL/wolfssh/blob/master/wolfssh/ssh.h) 提供 wolfSSH_SetIORecv、wolfSSH_SetIOSend 和 wolfSSH_SetUserAuth。现有 [lwIP 配置](../../external/network/lwipopts.h) 为 NO_SYS，未启用 socket 和 netconn。直接移植 OpenSSH sshd 或 Dropbear 还要适配描述符、进程和系统账户，暂缓。宿主 OpenSSH 作为独立互通对端。

## D1a · 先验证平台

1. 查实机 CPU 能力和系统可用熵源，记录成功与失败路径。QEMU 可先评估 virtio-rng，实机单独验证硬件源及其故障报告。经审查的种子接口接入 [wolfCrypt 随机数模块](https://github.com/wolfSSL/wolfssl/blob/master/wolfcrypt/src/random.c)，由库负责生成和重播种。禁止用 PIT、MAC、固定种子或镜像中共享的随机文件代替。无可信源时报告原因，禁止监听，运行中重播种失败则停止 SSH。离线生成主机密钥仍需每次握手有新鲜随机数。
2. 选择相互兼容、已审查安全公告的稳定版本，记录标签、来源、哈希、裁剪选项、补丁和 [上游许可](https://www.wolfssl.com/license/)，与仓库 [GPLv3](../../LICENSE) 一并核对分发要求。单列构建目录和对象，避免 [build.mk](../../external/network/build.mk) 的通配符把 SSH 带入默认镜像。先做目标平台链接、库自测和内存分配失败测试。记录镜像、栈、堆和握手峰值，对照装载限制后确定硬上限。
3. 每台设备独立生成并持久化主机私钥，由可信本地介质预置或由具备可信随机源的设备首次生成。拟用 /SSH/HOST.KEY 和 /SSH/ADMIN.PUB，后者只存管理员公钥。SSH 文件不入仓库、通用镜像或 /SHARE，不经匿名 FTP 下发私钥或更新授权。宿主独立取得主机公钥并固定指纹。密钥丢失或损坏时禁止自动换钥。当前 FAT 无可靠的本地私钥隔离，限隔离实验环境。

## D1b · 接入 TCP 2222

- 新增独立实验构建目标和独立对象路径。保留 NET.CFG 的 ECHO、FTP 行为，拟新增 SSH 和 FTP+SSH 两种显式模式，SSH 单独模式关闭匿名 FTP 及回显。组合模式仅用于隔离联验。分别记录端点状态和错误，NETWORK READY 不能替代 SSH 就绪。QEMU 仅转发宿主 127.0.0.1:2222。
- NETWORK 继续独占网卡。lwIP raw 回调收发有界队列，按实际消费归还 TCP 窗口。处理部分写、发送空间不足、FIN 和 RST。回调中不握手、不递归调用 lwIP。由 [事件循环](../../external/network/network.c) 的 ssh_step 推进 wolfSSH_accept 和通道，按库的 WANT_READ / WANT_WRITE 语义恢复。队列有工作时避免长睡眠，等待对端时按最早超时唤醒。
- 初始只允许一个连接、一个 session 通道。限制握手、认证尝试、空闲和关闭等待。实测单次库调用最长耗时、PIT 时间和并发 ping/FTP 延迟。如果同步密码操作拖住协议计时，先将库运算移到独立工作任务，通过有界队列交换字节，lwIP 仍只由 NETWORK 调用。
- 仅允许 admin 公钥登录，授权检查同时匹配用户名和完整公钥，必须等库确认签名认证成功才允许通道。首选验证双方默认支持的 Ed25519 主机及用户密钥，记录实际协商结果。拒绝密码、匿名、转发、PTY、shell 和子系统。仅精确匹配 exec 请求 lwos-version，直接返回固定文本 LWOS D1、换行和退出码 0，不拼接或调用 CCP。

## D1c · 验收和回退

预先将可信主机公钥登记在测试专用 known_hosts，条目使用 [192.168.77.2]:2222。以下为计划中的实机验收命令，QEMU 换为 127.0.0.1 并登记相应条目。

```sh
ssh -T -p 2222 -i ./lwos_admin -o IdentitiesOnly=yes -o BatchMode=yes \
    -o StrictHostKeyChecking=yes -o UserKnownHostsFile=./known_hosts \
    admin@192.168.77.2 lwos-version
```

| 场景 | 通过条件 |
| --- | --- |
| PC、Q35、实机分别冷启动两次 | 指纹稳定，授权命令输出与退出码正确，换设备不共用主机密钥 |
| 错误指纹、错误用户、未授权密钥、其他命令 | 客户端拒绝错误主机，服务端拒绝未授权访问和命令，无本地副作用 |
| 缺熵、缺密钥、内存不足 | SSH 明确失败，TTY0 可用，组合模式下已启用的 FTP 仍可使用 |
| 慢连接、断线、重复连接、长连接换钥 | 超时可回收，重连成功，内存和 PCB 无持续增长，网络定时器持续工作 |
| 回归 | 保留 make test-connection，新增 make test-ssh，验证 FTP 上传下载比对、GHOST 和 Alt+数字切换 |

实机先备份 NETWORK.EXE 和 NET.CFG，在 TTY0 本地切换并保留恢复命令。恢复旧程序和配置后重启。若 D1a 引入 ABI 或 RESMAN 变化，另列配套清单并成套回退。网络版仍无法使用 NETRECV。

## D2 · 远程 CCP

D1 通过后再接 [终端设计](../P01-ServiceFramework/06-tty.md)。先用本地字节流验证独立终端，再接 SSH PTY、尺寸、回显、控制键和前台子程序。远端不绑定 TTY0、不改变 fgconsole 或 wantconsole、不领取实体 HID。明确任务权限、断线回收和本地撤销后才放开交互命令。SFTP 和远程桌面转发单独规划。
