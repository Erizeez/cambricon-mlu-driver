# Linux 6.8 / MLU370 适配记录

## 目标环境

- 目标主机：Toy1
- 操作系统：Ubuntu 24.04.4
- 内核：`6.8.0-100-generic`
- 架构：x86_64
- 设备：PCI ID `CABC:0370`，两张 MLU370
- 驱动基线：提交 `e1dc173442f13f82f0ff5d352d4f4a614f6b3d8c`，版本 5.10.13
- 适配分支：`linux-6.8-mlu370`

## 已适配接口

兼容层覆盖 Linux 6.8 中影响该驱动的主要接口变化：

- `get_user_pages*()`、`access_ok()` 和 VMA iterator
- `vm_flags` 修改、mmap 锁和 `vm_map_ram()`
- `class_create()`、设备 `devnode/uevent` 回调签名
- `eventfd_signal()`、`iommu_map()` 和 PCI DMA API
- `fcheck()`、`kernel_read/kernel_write()`、`vfs_mkdir()`
- UART `set_termios()` 和 `uart_remove_one_port()` 签名

## 构建验证

使用从 Toy1 只读取得的内核头文件，在本机临时 worktree 构建：

```sh
taskset -c 4-15 nice -n 10 ionice -c 3 \
  make -j1 CC=gcc HOSTCC=gcc \
  KERN_DIR=/tmp/toy1-linux-headers \
  KERNEL_SOURCES=/tmp/toy1-linux-headers \
  KERNEL_OUTPUT=/tmp/toy1-linux-headers \
  CNDRV_WERROR=0
```

构建成功生成：

- `cambricon-drv.ko`
- `cambricon-gdrdrv.ko`

`cambricon-peermem.ko` 默认不构建，因为 Toy1 的内核没有导出
`ib_register_peer_memory_client` 和 `ib_unregister_peer_memory_client`。
只有在目标内核提供这些 IB peer-memory 符号时，才使用
`CNDRV_BUILD_PEERMEM=1` 构建它。

主模块的 vermagic 为：

```text
6.8.0-100-generic SMP preempt mod_unload modversions
```

`CNDRV_WERROR=0` 是必要的开发构建选项：原始代码在 GCC 16/Linux 6.8 下仍有大量历史性的 `-Wmissing-prototypes` 和枚举告警。严格模式会因这些既有告警失败，但不会再出现本次 API 适配相关的编译错误。

## 固件与运行验证

MLU370 固件仍使用仓库内的 `lib/firmwares/mlu370/firmware_sys.img`。

已在 Toy1 做过一次非持久化加载验证：主模块返回 `insmod_rc=0`，两张
MLU370 均完成 PCI 绑定，固件 `5.10.13` 均完成 bringup。

在首次验证中，加载后约 5 秒，驱动的自动 P2P 初始化在
`cn_p2pshm_post_init_work -> cn_pci_dma_p2p -> cn_gdma_tx_go` 路径触发了
Linux page fault/Oops。现已增加 `p2pshm_enable` 模块参数，在 Linux 6.8+
默认关闭 legacy P2PSHM/P2P 路径；如需专项调试，可显式传入
`p2pshm_enable=1`。
首次验证造成的卡住卸载线程需要通过重启清理。

下一步应在确认可回滚窗口后进行：

1. 备份 Toy1 当前驱动、固件和 `dmesg`，并重启清理本次 Oops 状态。
2. 修复或隔离 P2P 矩阵检测，再次验证模块加载及固件启动日志。
3. 检查两张卡的 `/proc/driver/cambricon` 信息和温度。
4. 做基础内存、PCIe 带宽及加卸载压力测试。

GUP、DMA、IOMMU 和固件启动属于运行时高风险路径；编译成功不等于已经完成硬件验证。
