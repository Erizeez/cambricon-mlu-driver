/*
 * This file is part of cambricon pcie driver
 *
 * Copyright (c) 2018, Cambricon Technologies Corporation Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 and
 * only version 2 as published by the Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 */

#include <linux/init.h>
#include <linux/module.h>
#include <linux/moduleparam.h>
#include <linux/pci.h>
#include <linux/fs.h>
#include <linux/interrupt.h>
#include <linux/wait.h>
#include <linux/sched.h>
#include <linux/version.h>
#include <linux/io.h>
#include <linux/uaccess.h>
#include <linux/delay.h>
#include <linux/kthread.h>
#include <linux/err.h>
#include <linux/types.h>
#if (KERNEL_VERSION(4, 18, 0) > LINUX_VERSION_CODE)
#include <linux/pcieport_if.h>
#endif
#include <linux/pci_hotplug.h>
#include <linux/scatterlist.h>
#include <linux/vmalloc.h>
#include <linux/dma-mapping.h>
#include <linux/list.h>
#include <linux/kernel.h>
#include <linux/jiffies.h>
#include <linux/ioctl.h>
#include <linux/errno.h>
#include <linux/aer.h>
#include <linux/platform_device.h>
#include <linux/semaphore.h>
#include <linux/iommu.h>

#include "cndrv_core.h"
#include "cndrv_bus.h"
#include "cndrv_ioctl.h"
#include "pcie_dma.h"
#include "cndrv_pci.h"
#include "cndrv_mm.h"
#include "cndrv_domain.h"
#include "cndrv_debug.h"

static void cn_pci_pre_exit(struct cn_pcie_set *pcie_set);
static size_t cn_pci_dma_transfer(struct pcie_dma_task *task);
static struct pcie_dma_task *cn_pci_get_dma_idle_task(struct cn_pcie_set *pcie_set, DMA_DIR_TYPE direction);
static void cn_pci_put_dma_idle_task(struct cn_pcie_set *pcie_set,
		struct pcie_dma_task *task);
static void cn_pci_init_dma_task(struct pcie_dma_task *task, struct transfer_s *t,
		enum CN_PCIE_DMA_TYPE type, struct cn_pcie_set *pcie_set);
#include "pcie_interrupt.c"
#include "pcie_bar.c"
#include "pcie_dma.c"
#include "pcie_p2p.c"
#include "pcie_async.c"
#include "pcie_common.c"

static int cn_pci_sriov_cfg_init(struct cn_pcie_set *pcie_set, int numvfs);
static int cn_pci_sriov_cfg_deinit(struct cn_pcie_set *pcie_set);
static int cn_pci_sriov_configure(struct pci_dev *pdev, int numvfs);
static void *cn_pci_domain_init(const void *cfg, void *pcie_priv);
static int cn_pci_domain_exit(void *pcie_priv);
static int cn_pci_guest_save_prepare(void *pcie_priv);
static int cn_pci_guest_restore_complete(void *pcie_priv);
static void *cn_pci_sriov_init(const void *cfg, void *pcie_priv);
static void *cn_pci_sriov_reinit(const void *cfg, void *pcie_priv);
static int cn_pci_sriov_exit(void *sriov);

#define CAMBR_DEVICE(vendor_id, dev_id, info)  {	\
	PCI_DEVICE(vendor_id, dev_id),			\
	.driver_data = (kernel_ulong_t)&info		\
	}

extern struct cn_pci_info c50_pci_info;
extern struct cn_pci_info c50_vf_pci_info;

static int policy_check(struct pci_dev *pdev, struct cn_pcie_set *pcie_set, int checkbit);

static const struct pci_device_id cn_pci_ids_mlu590[] = {
	CAMBR_DEVICE(cambricon_dm_VID, CN_C50_DID, c50_pci_info),
	CAMBR_DEVICE(cambricon_dm_VID, CN_C50_VF_DID, c50_vf_pci_info),
	CAMBR_DEVICE(cambricon_dm_VID, CN_C50_S_DID, c50_pci_info),
	CAMBR_DEVICE(cambricon_dm_VID, CN_C50_S_VF_DID, c50_vf_pci_info),
	CAMBR_DEVICE(cambricon_dm_VID, CN_C50_M_DID, c50_pci_info),
	CAMBR_DEVICE(cambricon_dm_VID, CN_C50_M_VF_DID, c50_vf_pci_info),
	CAMBR_DEVICE(cambricon_dm_VID, CN_C50_L_DID, c50_pci_info),
	CAMBR_DEVICE(cambricon_dm_VID, CN_C50_L_VF_DID, c50_vf_pci_info),
	CAMBR_DEVICE(cambricon_dm_VID, CN_C50_T_DID, c50_pci_info),
	CAMBR_DEVICE(cambricon_dm_VID, CN_C50_T_VF_DID, c50_vf_pci_info),
	{}
};

static const struct pci_device_id cn_pci_sriov_ids_mlu590[] = {
	CAMBR_DEVICE(cambricon_dm_VID, CN_C50_DID, c50_pci_info),
	CAMBR_DEVICE(cambricon_dm_VID, CN_C50_S_DID, c50_pci_info),
	CAMBR_DEVICE(cambricon_dm_VID, CN_C50_M_DID, c50_pci_info),
	CAMBR_DEVICE(cambricon_dm_VID, CN_C50_L_DID, c50_pci_info),
	CAMBR_DEVICE(cambricon_dm_VID, CN_C50_T_DID, c50_pci_info),
	{}
};


MODULE_DEVICE_TABLE(pci_cn_pci_ids_mlu590, cn_pci_ids_mlu590);
MODULE_DEVICE_TABLE(pci_cn_pci_sriov_ids_mlu590, cn_pci_sriov_ids_mlu590);

#define DRV_MODULE_NAME		"cambricon-pci-drv_mlu500"

static void cn_pci_mem_write32(void *pcie_priv, unsigned long offset, u32 val)
{
	struct cn_pcie_set *pcie_set;

	pcie_set = (struct cn_pcie_set *)pcie_priv;
	iowrite32(val, pcie_set->share_mem[0].virt_addr + offset);
}

static void cn_pci_mem_write64(void *pcie_priv, unsigned long offset, u64 val)
{
	struct cn_pcie_set *pcie_set;
	pcie_set = (struct cn_pcie_set *)pcie_priv;
	iowrite32(LOWER32(val), pcie_set->share_mem[0].virt_addr + offset);
	iowrite32(UPPER32(val), pcie_set->share_mem[0].virt_addr + offset + 4);
}

static u64 cn_pci_mem_read64(void *pcie_priv, unsigned long offset)
{
	struct cn_pcie_set *pcie_set;
	u64 data;

	pcie_set = (struct cn_pcie_set *)pcie_priv;

	data = ioread32(pcie_set->share_mem[0].virt_addr + offset + 4);
	data <<= 32;
	data |= ioread32(pcie_set->share_mem[0].virt_addr + offset);
	return data;
}

static u32 cn_pci_mem_read32(void *pcie_priv, unsigned long offset)
{
	struct cn_pcie_set *pcie_set;

	pcie_set = (struct cn_pcie_set *)pcie_priv;
	return ioread32(pcie_set->share_mem[0].virt_addr + offset);
}

static int cn_pci_bar_write(void *pcie_priv, u64 d_addr, unsigned long h_addr, size_t len)
{
	struct cn_pcie_set *pcie_set;

	pcie_set = (struct cn_pcie_set *)pcie_priv;
	if (!pcie_set->ops->bar_write) {
		cn_dev_pcie_err(pcie_set, "bar_write is NULL");
		return -1;
	}

	return pcie_set->ops->bar_write(h_addr, d_addr, len, pcie_set);
}

static int cn_pci_bar_read(void *pcie_priv, u64 d_addr, unsigned long h_addr, size_t len)
{
	struct cn_pcie_set *pcie_set;

	pcie_set = (struct cn_pcie_set *)pcie_priv;
	if (!pcie_set->ops->bar_read) {
		cn_dev_pcie_err(pcie_set, "bar_read is NULL");
		return -1;
	}

	return pcie_set->ops->bar_read(h_addr, d_addr, len, pcie_set);
}

static void cn_pci_mb(void *pcie_priv)
{
	struct cn_pcie_set *pcie_set;

	pcie_set = (struct cn_pcie_set *)pcie_priv;

	if (!(pcie_set->ops->pci_mb)) {
		cn_dev_pcie_err(pcie_set, "pci_mb function is NULL");
		return;
	}
	pcie_set->ops->pci_mb(pcie_set);
}

static int cn_pci_check_available(void *pcie_priv)
{
	struct cn_pcie_set *pcie_set;

	pcie_set = (struct cn_pcie_set *)pcie_priv;
	if (!(pcie_set->ops->check_available)) {
		return 0;
	}
	return pcie_set->ops->check_available(pcie_set);
}

static int cn_pci_get_mem_cnt(void *pcie_priv)
{
	struct cn_pcie_set *pcie_set;

	pcie_set = (struct cn_pcie_set *)pcie_priv;
	return pcie_set->share_mem_cnt;
}

static CN_MEM_TYPE cn_pci_get_mem_type(void *pcie_priv, int index)
{
	struct cn_pcie_set *pcie_set;

	pcie_set = (struct cn_pcie_set *)pcie_priv;
	return pcie_set->share_mem[index].type;
}

static unsigned long cn_pci_get_mem_size(void *pcie_priv, int index)
{
	struct cn_pcie_set *pcie_set;

	pcie_set = (struct cn_pcie_set *)pcie_priv;
	return pcie_set->share_mem[index].win_length;
}

static void *cn_pci_get_mem_base(void *pcie_priv, int index)
{
	struct cn_pcie_set *pcie_set;

	pcie_set = (struct cn_pcie_set *)pcie_priv;
	return pcie_set->share_mem[index].virt_addr;
}

static unsigned long cn_pci_get_mem_phyaddr(void *pcie_priv, int index)
{
	struct cn_pcie_set *pcie_set;

	pcie_set = (struct cn_pcie_set *)pcie_priv;
	return pcie_set->share_mem[index].phy_addr;
}

static unsigned long cn_pci_get_mem_virtaddr(void *pcie_priv, int index)
{
	struct cn_pcie_set *pcie_set;

	pcie_set = (struct cn_pcie_set *)pcie_priv;
	return (unsigned long)pcie_set->share_mem[index].virt_addr;
}

static u64 cn_pci_get_device_addr(void *pcie_priv, int index)
{
	struct cn_pcie_set *pcie_set;

	pcie_set = (struct cn_pcie_set *)pcie_priv;
	return pcie_set->share_mem[index].device_addr;
}

static unsigned long cn_pci_get_reg_size(void *pcie_priv)
{
	struct cn_pcie_set *pcie_set;

	pcie_set = (struct cn_pcie_set *)pcie_priv;
	return pcie_set->bar0_set.reg_win_length;
}

static void *cn_pci_get_reg_base(void *pcie_priv)
{
	struct cn_pcie_set *pcie_set;

	pcie_set = (struct cn_pcie_set *)pcie_priv;
	return pcie_set->bar0_set.reg_virt_base;
}

static unsigned long cn_pci_get_reg_phyaddr(void *pcie_priv)
{
	struct cn_pcie_set *pcie_set;

	pcie_set = (struct cn_pcie_set *)pcie_priv;
	return pcie_set->bar0_set.reg_phy_addr;
}

static int cn_pci_set_dma_err_inject_flag(void *pcie_priv, int data)
{
	struct cn_pcie_set *pcie_set;

	pcie_set = (struct cn_pcie_set *)pcie_priv;
	cn_dev_pcie_info(pcie_set, "Set DMA Error Inject Flag : [%d > %d]",
		pcie_set->dfx.dma_err_inject_flag, data);
	pcie_set->dfx.dma_err_inject_flag = data;

	return pcie_set->dfx.dma_err_inject_flag;
}

static int cn_pci_set_dma_mask(struct pci_dev *pdev,
	struct cn_pcie_set *pcie_set)
{
	static int mask[] = {48, 32};
	int i;

	for (i = 0; i < ARRAY_SIZE(mask); i++) {
		if (!pci_set_dma_mask(pdev, DMA_BIT_MASK(mask[i]))) {
			pci_set_consistent_dma_mask(pdev, DMA_BIT_MASK(mask[i]));
			cn_dev_pcie_info(pcie_set, "set pcie dma mask%d ok", mask[i]);
			return 0;
		}
	}

	cn_dev_pcie_err(pcie_set, "set pcie dma mask err");
	return -EINVAL;
}

__attribute__((unused)) static int
cn_pci_link_check(struct cn_pcie_set *pcie_set)
{
	struct pci_dev *pdev = pcie_set->pdev;
	int ret;
	int bit = 0;
	int value = 0;
	int error = 0;

	if (g_platform_type != MLU_PLAT_ASIC)
		return 0;

	cn_dev_pcie_info(pcie_set, "PCIe link check bits 0x%x", link_check);
	if (!link_check) {
		return 0;
	}
	value = link_check;
	do {
		bit++;
		if (value & 0x1) {
			ret = policy_check(pdev, pcie_set, bit);
			if (ret) {
				error++;
			}
		}
		value >>= 1;
	} while (value);

	if (error) {
		cn_dev_pcie_err(pcie_set, "PCIe link check has error");
		return -EACCES;
	}

	return 0;
}

static int cn_pci_in_position_check(struct cn_pcie_set *pcie_set)
{
	struct pci_dev *pdev = pcie_set->pdev;
	u32 reg_data;

	/* Determine the card's in-position state */
	pci_read_config_dword(pdev, PCI_COMMAND, &reg_data);
	if (reg_data == REG_VALUE_INVALID) {
		cn_dev_pcie_err(pcie_set, "PCIE link status abnormal, value = %#x", reg_data);
		return -1;
	}

	return 0;
}

static int cn_pci_pre_init(struct cn_pcie_set *pcie_set)
{
	struct pci_dev *pdev = pcie_set->pdev;

	if (cn_pci_in_position_check(pcie_set))
		return -ENODEV;

#if (defined(__i386__) || defined(__x86_64__) || defined(__X86__))
	if (unlikely(cn_pci_link_check(pcie_set)))
		return -EACCES;
#endif

	if (unlikely(pci_enable_device(pcie_set->pdev)))
		return -EACCES;

	pci_set_master(pcie_set->pdev);

	if (pci_request_regions(pcie_set->pdev, pcie_set->dev_name)) {
		pci_disable_device(pcie_set->pdev);
		return -EACCES;
	}

	if (cn_pci_set_dma_mask(pdev, pcie_set))
		goto exit;

	return 0;
exit:
	pci_release_regions(pcie_set->pdev);
	pci_disable_device(pcie_set->pdev);
	return -1;
}

static int cn_pci_get_p2pshm_info(void *pcie_priv, struct p2pshm_attr *attr)
{
	struct cn_pcie_set *pcie_set = (struct cn_pcie_set *)pcie_priv;
	unsigned int shm_offset = cn_pci_get_reg_size(pcie_set);
	/* the width of SLV0 write is fixed */
	const u8 single_copy_sz = 4;

	attr->reg_type = SBTS_P2PSHM_REG_HW;
	attr->win_type = OUTB_WIN_CFG;
	attr->outb_win_idx = pcie_set->dob_set.dob_lvl2_pg_reserve_cnt;
	attr->outb_win_dev_pa = pcie_set->dob_set.ob_axi_addr + pcie_set->dob_set.dob_reserve_size;
	attr->outb_win_sz = pcie_set->dob_set.dob_lvl2_pg;
	attr->shm_pci_bus_addr = cn_pci_bus_address(pcie_set->pdev, 0) + shm_offset;
	attr->shm_cpu_phy_addr = pci_resource_start(pcie_set->pdev, 0) + shm_offset;
	attr->shm_host_kva = pcie_set->share_mem[0].virt_addr;
	attr->shm_dev_va = pcie_set->share_mem[0].device_addr;
	attr->shm_sz = pcie_set->share_mem[0].win_length;
	attr->single_copy_min_sz = single_copy_sz;
	attr->single_copy_max_sz = single_copy_sz;
	attr->dev = &pcie_set->pdev->dev;

	return 0;
}

static int cn_pci_set_bus(void *pcie_priv, void *bus_set)
{
	struct cn_pcie_set *pcie_set = (struct cn_pcie_set *)pcie_priv;

	pcie_set->state = PCIE_STATE_SET_BUS;
	pcie_set->bus_set = bus_set;

	return 0;
}

static int cn_pci_init(void *pcie_priv, void *bus_set)
{
	struct cn_pcie_set *pcie_set = (struct cn_pcie_set *)pcie_priv;
	int rc;
	struct cn_core_set *core;

	pcie_set->state = PCIE_STATE_INIT;
	pcie_set->bus_set = bus_set;
	core = pcie_set->bus_set->core;

	sema_init(&pcie_set->dfx.timeout_log_sem, 1);

	rc = cn_pci_dma_sync_init(pcie_set);
	if (unlikely(rc))
		return -1;

	if (pcie_set->ops->sync_write_init) {
		rc = pcie_set->ops->sync_write_init(pcie_set);
		if (unlikely(rc))
			return -1;
	}

	/* NOTE: Data_outbound reserve init must after cn_mem,
	 * because data outbound descripter data write depend on cn_mem.
	 * NOTE: mlu590 support host write data outbound sram but only init stage.
	 * NOTE: magpie unsupport host write data outbound sram and only support arm write.
	 */
	if (pcie_set->cfg.outbound_able && pcie_set->ops->dob_desc_pg_init)
		pcie_set->ops->dob_desc_pg_init(pcie_set);

	/*
	 * TCDP top_init
	 * NOTE: Why not put it into "pre_init : c50_pcie_pre_init"
	 *	Because it need the mem_set which can support SHM API.
	 */
	if (pcie_set->ops->tcdp_top_init) {
		rc = pcie_set->ops->tcdp_top_init(pcie_set);
		if (unlikely(rc))
			return -1;
	}

	if (pcie_set->ops->pcie_atomicop_init)
		pcie_set->ops->pcie_atomicop_init(pcie_set);

	rc = cn_pci_dma_async_init(pcie_set);
	if (unlikely(rc))
		return -1;

	if (pcie_set->ops->vf_notify_late_init) {
		rc = pcie_set->ops->vf_notify_late_init(pcie_set);
		if (unlikely(rc))
			return -1;
	}

	pcie_set->state = PCIE_STATE_NORMAL;

	if (core->domain_set) {
		pcie_set->dm_ops.init = cn_pci_domain_init;
		pcie_set->dm_ops.exit = cn_pci_domain_exit;
		pcie_set->dm_ops.stop = NULL;
		pcie_set->dm_ops.reinit = NULL;
		if (pcie_set->is_virtfn) {
			pcie_set->dm_ops.save_prepare = cn_pci_guest_save_prepare;
			pcie_set->dm_ops.restore_complete = cn_pci_guest_restore_complete;
			dm_register_ops_kernel(core->domain_set, DM_FUNC_VF, PCI,
						&pcie_set->dm_ops, pcie_set);
		} else
			dm_register_ops_kernel(core->domain_set, DM_FUNC_PF, PCI,
						&pcie_set->dm_ops, pcie_set);
	}

	cn_dev_pcie_info(pcie_set, "init end");

	return rc;
}

static void cn_pci_exit_cb(void *pcie_priv)
{
	struct cn_pcie_set *pcie_set = pcie_priv;

	cn_pci_dma_async_exit(pcie_set);

	if (pcie_set->ops->pcie_atomicop_exit)
		pcie_set->ops->pcie_atomicop_exit(pcie_set);

	if (pcie_set->ops->tcdp_top_exit)
		pcie_set->ops->tcdp_top_exit(pcie_set);

	if (pcie_set->ops->sync_write_exit)
		pcie_set->ops->sync_write_exit(pcie_set);

	cn_pci_dma_sync_exit(pcie_set);
}

static int cn_pci_linear_bar_late_init(struct cn_pcie_set *pcie_set)
{
	struct cn_core_set *core = pcie_set->bus_set->core;
	dev_addr_t linear_base;

	pcie_set->linear_bar.resource = pcie_get_specific_bar(4, pcie_set);
	if (!pcie_set->linear_bar.resource)
		return -1;

	linear_base = cn_mem_linear_get_base(core);
	pcie_set->linear_bar.axi_addr =
		pcie_set->ops->set_bar_window(linear_base,
		pcie_set->linear_bar.resource, pcie_set);
	pcie_set->linear_bar.offset =
		pcie_set->linear_bar.axi_addr - pcie_set->linear_bar.resource->bus_base;

	cn_dev_pcie_info(pcie_set, "linear_bar offset:%#llx axi_addr:%#llx bus_base:%#llx",
			pcie_set->linear_bar.offset,
			pcie_set->linear_bar.axi_addr,
			pcie_set->linear_bar.resource->bus_base);
	return 0;
}

static void cn_pci_linear_bar_late_exit(struct cn_pcie_set *pcie_set)
{
	if (pcie_set->linear_bar.resource) {
		pcie_put_bar(pcie_set->linear_bar.resource, pcie_set);
	}
}

static int cn_pci_late_init(void *pcie_priv)
{
	struct cn_pcie_set *pcie_set = pcie_priv;
	int rc;

	rc = cn_pci_linear_bar_late_init(pcie_set);
	if (unlikely(rc)) {
		cn_dev_pcie_err(pcie_set, "linear bar init failed");
		return -1;
	}

	if (pcie_set->ops->pll_irq_enable)
		return pcie_set->ops->pll_irq_enable(pcie_set);

	cn_dev_pcie_info(pcie_set, "pci late init end");
	return rc;
}

static int cn_pci_late_exit_cb(void *pcie_priv)
{
	struct cn_pcie_set *pcie_set = pcie_priv;
	struct async_task *async_task = NULL;
	struct hlist_node *tmp;
	int bkt;

	__sync_lock_test_and_set(&pcie_set->state, PCIE_STATE_STOP);
	while (pcie_set->dma_set.task_num) {
		cn_dev_pcie_info(pcie_set,
			"pcie_set->dma_set.task_num = %d", pcie_set->dma_set.task_num);
		usleep_range(1000, 1100);
	}

	mutex_lock(&pcie_set->async_set.async_task_hash_lock);
	hash_for_each_safe(pcie_set->async_set.async_task_htable,
					bkt, tmp, async_task, hlist) {
		hash_del(&async_task->hlist);
		cn_pci_dma_trigger_task_release(async_task);
	}
	mutex_unlock(&pcie_set->async_set.async_task_hash_lock);

	cn_pci_linear_bar_late_exit(pcie_set);
	return 0;
}

static int cn_pci_dma_stop(void *pcie_priv)
{
	struct cn_pcie_set *pcie_set = (struct cn_pcie_set *)pcie_priv;

	cn_pci_sriov_cfg_deinit(pcie_set);

	__sync_lock_test_and_set(&pcie_set->state, PCIE_STATE_STOP);
	while (pcie_set->dma_set.task_num) {
		cn_dev_pcie_info(pcie_set,
			"pcie_set->dma_set.task_num = %d", pcie_set->dma_set.task_num);
		usleep_range(1000, 1100);
	}

	if (pcie_set->ops->sriov_pf_exit)
		pcie_set->ops->sriov_pf_exit(pcie_set);

	return 0;
}

static int client_remove_devices_fn(struct device *dev, void *unused)
{
	struct platform_device *pdev = to_platform_device(dev);

	platform_device_unregister(pdev);

	return 0;
}

static void client_devices_unregister(struct device *dev)
{
	device_for_each_child(dev, NULL, client_remove_devices_fn);
}

static void cn_pci_pre_exit(struct cn_pcie_set *pcie_set)
{
	struct pci_dev *pci_dev = pcie_set->pdev;

	client_devices_unregister(&pci_dev->dev);
	pci_disable_pcie_error_reporting(pci_dev);

	pci_release_regions(pci_dev);
	pci_disable_device(pci_dev);
}

static void cn_pci_debug_dump_reg(void *pcie_priv)
{
	struct cn_pcie_set *pcie_set = (struct cn_pcie_set *)pcie_priv;

	if (!(pcie_set->ops->pcie_debug_dump_reg)) {
		cn_dev_pcie_err(pcie_set, "pcie_debug_dump_reg is NULL");
		return;
	}
	pcie_set->ops->pcie_debug_dump_reg(pcie_set);
}

static void cn_pci_show_info(void *pcie_priv)
{
	struct cn_pcie_set *pcie_set = (struct cn_pcie_set *)pcie_priv;
	struct pcie_dma_task test_task;
	struct transfer_s t;

	memset(&t, 0, sizeof(t));
	memset(&test_task, 0, sizeof(test_task));
	test_task.transfer = &t;
	cn_pci_print_channel_state(&test_task, pcie_set);
	cn_pci_dump_reg_info(pcie_set);
}

static int cn_pci_interrupt_info(void *pcie_priv, struct int_occur_info_s *int_occur_info)
{
	unsigned int index = 0;
	struct cn_pcie_set *pcie_set = (struct cn_pcie_set *)pcie_priv;

	for (index = 0; index < INTERRUPT_IRQ_NUM; index++) {
		int_occur_info->int_occur_count[index] = pcie_set->irq_set.irq_desc[index].occur_count;
	}

	return 0;
}

static int cn_pci_get_irq_by_desc(void *pcie_priv, char *irq_desc)
{
	struct cn_pcie_set *pcie_set = (struct cn_pcie_set *)pcie_priv;

	if (!pcie_set->ops->get_irq_by_desc) {
		cn_dev_pcie_err(pcie_set, "ops get_irq_by_desc is NULL");
		return -1;
	}

	return pcie_set->ops->get_irq_by_desc(irq_desc, pcie_set);
}

static int cn_pci_get_outbound_size(void *pcie_priv)
{
	struct cn_pcie_set *pcie_set = (struct cn_pcie_set *)pcie_priv;

	return pcie_set->dob_set.dob_lvl2_pg;
}

static int cn_pci_get_outbound_cnt(void *pcie_priv)
{
	struct cn_pcie_set *pcie_set = (struct cn_pcie_set *)pcie_priv;

	return pcie_set->dob_set.dob_lvl2_pg_reserve_cnt;
}

static struct page *cn_pci_get_outbound_pages(void *pcie_priv, int index)
{
	struct cn_pcie_set *pcie_set = (struct cn_pcie_set *)pcie_priv;

	return pcie_set->dob_set.share_mem_pages[index];
}

static int cn_pci_get_outbound_able(void *pcie_priv)
{
	struct cn_pcie_set *pcie_set = (struct cn_pcie_set *)pcie_priv;

	return pcie_set->cfg.outbound_able;
}

static int cn_pci_get_pcie_sram_able(void *pcie_priv)
{
	struct cn_pcie_set *pcie_set = (struct cn_pcie_set *)pcie_priv;

	return pcie_set->cfg.pcie_sram_able;
}

static int cn_pci_get_sync_write_able(void *pcie_priv)
{
	struct cn_pcie_set *pcie_set = (struct cn_pcie_set *)pcie_priv;

	return pcie_set->cfg.sync_write_able;
}

static int cn_pci_get_dob_iova(void *src, void *dst, u64 device_addr,
						size_t size, dma_addr_t *iova)
{
	struct cn_pcie_set *src_set = (struct cn_pcie_set *)src;
	struct cn_pcie_set *dst_set = (struct cn_pcie_set *)dst;

	if (!src_set->ops->get_dob_iova)
		return -1;

	return src_set->ops->get_dob_iova(src_set, dst_set, device_addr, size, iova);
}

static int cn_pci_get_dob_win_info(void *pcie_priv,
				int *lvl1_pg, int *lvl1_pg_cnt, u64 *lvl1_base,
				int *lvl2_pg, int *lvl2_pg_cnt, u64 *lvl2_base)
{
	struct cn_pcie_set *pcie_set = (struct cn_pcie_set *)pcie_priv;

	if (!pcie_set->ops->get_dob_win_info)
		return -1;

	pcie_set->ops->get_dob_win_info(pcie_set, lvl1_pg, lvl1_pg_cnt, lvl1_base,
						lvl2_pg, lvl2_pg_cnt, lvl2_base);

	return 0;
}

static void *cn_pci_dob_win_alloc(void *pcie_priv, u64 device_addr, size_t size)
{
	struct cn_pcie_set *pcie_set = (struct cn_pcie_set *)pcie_priv;

	if (!pcie_set->ops->dob_win_alloc)
		return NULL;

	return pcie_set->ops->dob_win_alloc(pcie_set, device_addr, size);
}

static void cn_pci_dob_win_free(void *pcie_priv, u64 device_addr)
{
	struct cn_pcie_set *pcie_set = (struct cn_pcie_set *)pcie_priv;

	if (!pcie_set->ops->dob_win_free)
		return;

	pcie_set->ops->dob_win_free(pcie_set, device_addr);
}

static u32 cn_pci_get_heartbeat_cnt(void *pcie_priv)
{
	struct cn_pcie_set *pcie_set = (struct cn_pcie_set *)pcie_priv;

	return pcie_set->dfx.heartbeat_cnt;
}

static u32 cn_pci_get_soft_retry_cnt(void *pcie_priv)
{
	return 0;
}

static u32 cn_pci_get_p2p_exchg_cnt(void *pcie_priv)
{
	struct cn_pcie_set *pcie_set = (struct cn_pcie_set *)pcie_priv;

	return pcie_set->dfx.p2p_exchg_cnt;
}

static u64 cn_pci_get_linear_bar_offset(void *pcie_priv)
{
	struct cn_pcie_set *pcie_set = (struct cn_pcie_set *)pcie_priv;

	return pcie_set->linear_bar.offset;
}

static int cn_pci_get_async_proc_info(void *pcie_priv, struct async_proc_info_s *async_proc_info)
{
	struct cn_pcie_set *pcie_set = (struct cn_pcie_set *)pcie_priv;

	async_proc_info->arm_trigger_dma_cnt = pcie_set->async_set.arm_trigger_dma_cnt;
	async_proc_info->host_trigger_dma_cnt = pcie_set->async_set.host_trigger_dma_cnt;
	async_proc_info->arm_trigger_p2p_cnt = pcie_set->async_set.arm_trigger_p2p_cnt;
	async_proc_info->host_trigger_p2p_cnt = pcie_set->async_set.host_trigger_p2p_cnt;

	return 0;
}

static int cn_pci_get_dma_channel_info(void *pcie_priv, struct dma_channel_info_s *dma_channel_info)
{
	unsigned int index = 0;
	struct pcie_dma_task *normal_task;
	struct cn_pcie_set *pcie_set = (struct cn_pcie_set *)pcie_priv;
	struct dma_channel_info **list;
	int cnt, order, i;

	for (index = 0; index < pcie_set->dma_set.max_phy_channel; index++) {
		for (i = 0; i < pcie_set->dma_set.dma_fetch_buff; i++) {
			if (pcie_set->dma_set.running_channels[index][i]) {
				++dma_channel_info->phy_channel;
			}
		}
	}

	for (i = 0; i < pcie_set->dma_set.shared_channel_cnt;  i++) {
		if (pcie_set->dma_set.shared_channel_list[i]->status != CHANNEL_IDLE)
			++dma_channel_info->sh_virt_channel;
	}

	for (index = 0; index < DMA_TASK_MAX; index++) {
		normal_task = pcie_set->dma_set.task_table[index];
		for (order = pcie_set->dma_set.max_desc_order - 1; order >= 0; order--) {
			list = normal_task->priv_order_table[order].list;
			cnt = normal_task->priv_order_table[order].number;

			for (i = 0; i < cnt; i++) {
				if (list[i]->status != CHANNEL_IDLE)
					++dma_channel_info->priv_virt_channel;
			}
		}
	}

	if (pcie_set->cfg.arm_trigger_enable) {
		dma_channel_info->async_desc_resource =
			bitmap_weight(pcie_set->async_set.async_desc_bitmap,
			pcie_set->async_set.async_desc_num);
		dma_channel_info->async_task_resource =
			bitmap_weight(pcie_set->async_set.async_task_bitmap,
			pcie_set->async_set.async_static_task_num);
	}

	for (index = 0; index < DMA_TASK_MAX; index++) {
		normal_task = pcie_set->dma_set.task_table[index];
		if (normal_task->status != DMA_TASK_IDLE)
			++dma_channel_info->normal_task_resource;
	}

	return 0;
}

static int cn_pci_get_atomicop_support(void *pcie_priv)
{
	struct cn_pcie_set *pcie_set = (struct cn_pcie_set *)pcie_priv;

	return pcie_set->cfg.atomicop_support;
}

static int cn_pci_get_atomicop_info(void *pcie_priv, struct pcie_atomicop_info_s *info)
{
	struct cn_pcie_set *pcie_set = (struct cn_pcie_set *)pcie_priv;

	info->atomicop_support = pcie_set->cfg.atomicop_support;
	info->atomicop_host_va = pcie_set->atom_set.atomicop_host_va;
	info->atomicop_dev_va = pcie_set->atom_set.atomicop_dev_va;
	info->atomicop_desc_cnt = pcie_set->atom_set.atomicop_desc_cnt;

	return 0;
}

static struct device *cn_pci_get_dev(void *pcie_priv)
{
	struct cn_pcie_set *pcie_set;

	pcie_set = (struct cn_pcie_set *)pcie_priv;
	return &pcie_set->pdev->dev;
}

static struct device *cn_pci_get_vf_dev(void *pcie_priv, int vf_idx)
{
	struct cn_pcie_set *pcie_set;
	struct pci_dev *vf_pci_dev;
	int vf_bus;
	int vf_func;

	pcie_set = (struct cn_pcie_set *)pcie_priv;

	if (cn_core_is_vf(pcie_set->bus_set->core)) {
		cn_dev_pcie_info(pcie_set, "Only PF can call this func");
		return NULL;
	}

	vf_bus = pcie_set->ops->iov_virtfn_bus(pcie_set, vf_idx);
	vf_func = pcie_set->ops->iov_virtfn_devfn(pcie_set, vf_idx);
	vf_pci_dev = pci_get_domain_bus_and_slot(pci_domain_nr(pcie_set->pdev->bus),
		vf_bus, vf_func);

	if (!vf_pci_dev) {
		cn_dev_pcie_err(pcie_set, "vf_bus:%x vf_func:%x NULL", vf_bus, vf_func);
		return NULL;
	}

	return &vf_pci_dev->dev;
}

static int cn_pci_get_dma_info(void *pcie_priv, struct dma_info_s *dma_info)
{
	struct cn_pcie_set *pcie_set = (struct cn_pcie_set *)pcie_priv;

	if (pcie_set->cfg.p2p_mode == P2P_PULL_MODE) {
		dma_info->dma_data_total[DMA_D2H] = pcie_set->dfx.total_data[DMA_D2H];
		dma_info->dma_data_total[DMA_H2D] = pcie_set->dfx.total_data[DMA_H2D] +
						pcie_set->dfx.total_data[DMA_P2P];
	} else {
		dma_info->dma_data_total[DMA_D2H] = pcie_set->dfx.total_data[DMA_D2H] +
						pcie_set->dfx.total_data[DMA_P2P];
		dma_info->dma_data_total[DMA_H2D] = pcie_set->dfx.total_data[DMA_H2D];
	}

	return 0;
}

static int cn_pci_get_info(void *pcie_priv, struct bus_info_s *bus_info)
{
	struct cn_pcie_set *pcie_set = (struct cn_pcie_set *)pcie_priv;

	bus_info->bus_type = BUS_TYPE_PCIE;
	bus_info->info.pcie.device_id = pcie_set->pdev->devfn;
	bus_info->info.pcie.vendor = pcie_set->pdev->vendor;
	bus_info->info.pcie.subsystem_vendor = pcie_set->pdev->subsystem_vendor;
	bus_info->info.pcie.bus_num = pcie_set->pdev->bus->number;
	bus_info->info.pcie.device = pcie_set->pdev->device;
	bus_info->info.pcie.domain_id = pci_domain_nr(pcie_set->pdev->bus);

	return 0;
}

static int cn_pci_get_virtfn_bdf_info(void *pcie_priv, int domain_id,
					struct pci_bdf_info_s *bdf_info)
{
	int vf_idx;
	struct cn_pcie_set *pcie_set = (struct cn_pcie_set *)pcie_priv;

	vf_idx = cn_dm_get_vf_idx_by_domain_id(domain_id);
	if (vf_idx < 0)
		return -1;

	bdf_info->domain_nr = pci_domain_nr(pcie_set->pdev->bus);
	bdf_info->bus_num = pcie_set->ops->iov_virtfn_bus(pcie_set, vf_idx);
	bdf_info->devfn = pcie_set->ops->iov_virtfn_devfn(pcie_set, vf_idx);

	return 0;
}

static int cn_pci_get_isr_type(void *pcie_priv)
{
	struct cn_pcie_set *pcie_set = (struct cn_pcie_set *)pcie_priv;
	return pcie_set->irq_set.irq_type;
}

static int cn_pci_get_pcie_fw_info(void *pcie_priv, u64 *pcie_fw_info)
{
	*pcie_fw_info = 0;

	return 0;
}

static int cn_pci_get_lnkcap(void *pcie_priv, struct bus_lnkcap_info *lnk_info)
{
	struct cn_pcie_set *pcie_set = (struct cn_pcie_set *)pcie_priv;
	u32 rdata = 0;

	pcie_capability_read_dword(pcie_set->pdev, PCI_EXP_LNKCAP, &rdata);
	lnk_info->speed = rdata & 0x000F;
	lnk_info->width = (rdata & 0x03F0) >> 4;

	return 0;
}

static int cn_pci_get_curlnk(void *pcie_priv, struct bus_lnkcap_info *lnk_info)
{
	struct cn_pcie_set *pcie_set = (struct cn_pcie_set *)pcie_priv;
	u16 rdata = 0;

	pcie_capability_read_word(pcie_set->pdev, PCI_EXP_LNKSTA, &rdata);
	lnk_info->speed = rdata & 0x000F;
	lnk_info->width = (rdata & 0x03F0) >> 4;

	return 0;
}

static int cn_pci_get_vf_idx(void *pf_pcie_priv, void *vf_pcie_priv)
{
	int vf_totalnums;
	int vf_i;
	int vf_bus;
	int vf_func;
	struct cn_pcie_set *pf_pcie_set = (struct cn_pcie_set *)pf_pcie_priv;
	struct cn_pcie_set *vf_pcie_set = (struct cn_pcie_set *)vf_pcie_priv;

	if ((!pf_pcie_set) || (!vf_pcie_set)) {
		return -1;
	}

	if (!pf_pcie_set->pdev->is_physfn) {
		cn_dev_pcie_err(pf_pcie_set, "dev is not a physical function");
		return -1;
	}

	vf_totalnums = pci_sriov_get_totalvfs(pf_pcie_set->pdev);
	if (vf_totalnums < 0) {
		return -1;
	}

	if (!(pf_pcie_set->ops->iov_virtfn_bus &&
		pf_pcie_set->ops->iov_virtfn_devfn)) {
		return -1;
	}

	for (vf_i = 0; vf_i < vf_totalnums; vf_i++) {
		vf_bus = pf_pcie_set->ops->iov_virtfn_bus(pf_pcie_set, vf_i);
		vf_func = pf_pcie_set->ops->iov_virtfn_devfn(pf_pcie_set, vf_i);

		if (vf_bus == vf_pcie_set->pdev->bus->number &&
			vf_func == vf_pcie_set->pdev->devfn) {
			cn_dev_pcie_info(pf_pcie_set, "vf_i:%d number:(%d %d) devfn:(%d %d)",
				vf_i, pf_pcie_set->pdev->bus->number,
				vf_pcie_set->pdev->bus->number,
				pf_pcie_set->pdev->devfn, vf_pcie_set->pdev->devfn);
			return vf_i;
		}
	}

	return -1;
}

static u32 cn_pci_get_bdf(void *pcie_priv)
{
	struct cn_pcie_set *pcie_set = (struct cn_pcie_set *)pcie_priv;

	if (pcie_set->vf_priv_data) {
		return pcie_set->vf_priv_data->bdf;
	} else {
		return pcie_set->bdf;
	}
}

static u32 cn_pci_get_current_bdf(void *pcie_priv)
{
	struct cn_pcie_set *pcie_set = (struct cn_pcie_set *)pcie_priv;

	return pcie_set->bdf;
}

static int cn_pci_set_bdf(void *pcie_priv, u32 bdf)
{
	int ret = 0;
	struct cn_pcie_set *pcie_set = (struct cn_pcie_set *)pcie_priv;

	if (pcie_set->vf_priv_data) {
		pcie_set->vf_priv_data->bdf = bdf;
	} else {
		ret = -EINVAL;
	}

	if (pcie_set->ops->flush_irq) {
		pcie_set->ops->flush_irq(pcie_set);
	}

	return ret;
}

static inline void cn_pci_iov_set_numvfs(struct pci_dev *dev, int nr_virtfn)
{
	int pos;

	pos = pci_find_ext_capability(dev, PCI_EXT_CAP_ID_SRIOV);
	if (!pos)
		return;

	pci_write_config_word(dev, pos + PCI_SRIOV_NUM_VF, nr_virtfn);
}

static void cn_pci_save_and_disable(struct pci_dev *pdev)
{
	/*
	 * Wake-up device prior to save.  PM registers default to D0 after
	 * reset and a simple register restore doesn't reliably return
	 * to a non-D0 state anyway.
	 */
	pci_set_power_state(pdev, PCI_D0);

	pci_save_state(pdev);
	/*
	 * Disable the device by clearing the Command register, except for
	 * INTx-disable which is set.  This not only disables MMIO and I/O port
	 * BARs, but also prevents the device from being Bus Master, preventing
	 * DMA from the device including MSI/MSI-X interrupts.  For PCI 2.3
	 * compliant devices, INTx-disable prevents legacy interrupts.
	 */
	pci_write_config_word(pdev, PCI_COMMAND, PCI_COMMAND_INTX_DISABLE);
}

static int cn_pci_check_uncorrectable_status(struct pci_dev *pdev)
{
	unsigned int pos, i;
	unsigned int err_status = 0;

	static const struct {
		unsigned int err;
		char *info;
	} table[] = {
		{PCI_ERR_UNC_POISON_TLP, "Data link protocol"},
		{PCI_ERR_UNC_SURPDN, "Surprise Down"},
		{PCI_ERR_UNC_POISON_TLP, "Poisoned TLP"},
		{PCI_ERR_UNC_FCP, "Flow control protocol"},
		{PCI_ERR_UNC_COMP_TIME, "Completion Timeout"},
		{PCI_ERR_UNC_COMP_ABORT, "Completer Abort"},
		{PCI_ERR_UNC_UNX_COMP, "Unexpected Completion"},
		{PCI_ERR_UNC_RX_OVER, "Receiver Overflow"},
		{PCI_ERR_UNC_MALF_TLP, "Malformed TLP"},
		{PCI_ERR_UNC_ECRC, "ECRC Error status"},
		{PCI_ERR_UNC_UNSUP, "Unsupported request"},
		{PCI_ERR_UNC_ACSV, "ACS Violation"},
		{PCI_ERR_UNC_INTN, "internal error"},
		{PCI_ERR_UNC_MCBTLP, "mc blocked TLP"},
		{PCI_ERR_UNC_ATOMEG, "Atomic egress blocked"},
		{PCI_ERR_UNC_TLPPRE, "TLP prefix blocked"},
	};

	pos = pci_find_ext_capability(pdev, PCI_EXT_CAP_ID_ERR);
	if (pos) {
		pci_read_config_dword(pdev, pos + PCI_ERR_UNCOR_STATUS, &err_status);
		pr_info("pci uncorrectable error status register is :%#x\n",
			err_status);

		for (i = 0; i < ARRAY_SIZE(table); i++) {
			if (err_status & table[i].err)
				pr_err("%s\n", table[i].info);
		}
	} else
		pr_info("%s NO AER capability\n", pci_name(pdev));

	return err_status;
}

/*
 * cn_pci_error_detected - called when PCI error is detected
 *
 * This function is called after a PCI bus error affecting
 * this device has been detected.
 *
 * when this function is invoked , rc will invok link reset if AER error is fatal,that is
 * the @state is pci_channel_io_frozen.
 */
static pci_ers_result_t cn_pci_error_detected(struct pci_dev *pdev,
					pci_channel_state_t state)
{
	pci_ers_result_t ers_ret = PCI_ERS_RESULT_DISCONNECT;

	/*other device may be return need reset ,that cause slot reset is invoked.*/
	if (!cn_pci_check_uncorrectable_status(pdev))
		return PCI_ERS_RESULT_CAN_RECOVER;

	switch (state) {
	/*I/O channel is in normal state when AER severity is no fatal*/
	/*rc will not invoke hot reset*/
	case pci_channel_io_normal:
		/* do something before invoke mmio_enable */
		cn_pci_save_and_disable(pdev);
		ers_ret = PCI_ERS_RESULT_NEED_RESET;
		break;
	/*I/0 to channel is blocked when AER severity is fatal,and thend rc will invoke hot reset,
	 *but rc do not save.
	 */
	case pci_channel_io_frozen:
		pr_err("dev 0x%px, frozen state error, reset controller\n", pdev);
		cn_pci_save_and_disable(pdev);
		ers_ret = PCI_ERS_RESULT_NEED_RESET;
		break;
		/*pci card is dead,state never is this case through see hikey 4.1.8 kernel source code.*/
	case pci_channel_io_perm_failure:
		pr_err("dev 0x%px, frozen state error, req. disconnect\n", pdev);
		/*reset cannot deal with this error*/
		ers_ret = PCI_ERS_RESULT_DISCONNECT;
	}

	return ers_ret;
}

static pci_ers_result_t cn_pci_err_slot_reset(struct pci_dev *pdev)
{
	pr_err("restart after slot reset\n");

	if (pci_enable_device_mem(pdev))
		return PCI_ERS_RESULT_DISCONNECT;

	pci_set_master(pdev);
	pci_restore_state(pdev);
	pci_save_state(pdev);

	return PCI_ERS_RESULT_RECOVERED;
}

static void cn_pci_err_resume(struct pci_dev *pdev)
{
	pr_info("resume\n");

	pci_restore_state(pdev);

	cn_pci_cleanup_aer_uncorrect_error_status(pdev);
}

static const struct pci_error_handlers cn_pci_err_handler = {
	.error_detected = cn_pci_error_detected,
	.slot_reset = cn_pci_err_slot_reset,
	.resume = cn_pci_err_resume,
};

/* type = PCI_CAP_ID_MSI or PCI_CAP_ID_MSI */
static inline int is_msi_msix_capable(struct pci_dev *dev, int type)
{
	struct pci_bus *bus;

	if (!dev || dev->no_msi)
		return 0;

	for (bus = dev->bus; bus; bus = bus->parent)
		if (bus->bus_flags & PCI_BUS_FLAGS_NO_MSI)
			return 0;

	if (!pci_find_capability(dev, type))
		return 0;

	return 1;
}

__attribute__((unused)) static int is_pdev_slot(struct pci_dev *pdev)
{
	int type;

	type = pci_pcie_type(pdev);
	if (type == PCI_EXP_TYPE_ROOT_PORT || type == PCI_EXP_TYPE_DOWNSTREAM
		|| type == PCI_EXP_TYPE_PCIE_BRIDGE) {
		return (pcie_caps_reg(pdev) & PCI_EXP_FLAGS_SLOT);
	}
	return 0;
}

 __attribute__((unused))
 static int is_fault_link_slot(struct pci_dev *pdev, struct pci_dev *down_pdev,
				u16 speed, u16 current_width)
{
	u16 cap_speed, down_cap_speed;
	u16 cap_width, down_cap_width;
	u16 link_cap;
	pcie_capability_read_word(pdev, PCI_EXP_LNKCAP, &link_cap);
	cap_speed = link_cap & PCI_EXP_LNKCAP_SLS;
	cap_width = link_cap & PCI_EXP_LNKCAP_MLW;
	pcie_capability_read_word(down_pdev, PCI_EXP_LNKCAP, &link_cap);
	down_cap_speed = link_cap & PCI_EXP_LNKCAP_SLS;
	down_cap_width = link_cap & PCI_EXP_LNKCAP_MLW;

	if ((speed < cap_speed && speed < down_cap_speed)
			|| (current_width < cap_width && current_width < down_cap_width)) {
		return 1;
	}
	return 0;
}

__attribute__((unused))
static int less_than_g3X8(u16 speed, u16 current_width)
{
	if (speed == PCI_EXP_LNKCTL2_TLS_5_0GT ||
			speed == PCI_EXP_LNKCTL2_TLS_2_5GT ||
			current_width == PCI_EXP_LNKSTA_NLW_X1 ||
			current_width == PCI_EXP_LNKSTA_NLW_X2 ||
			current_width == PCI_EXP_LNKSTA_NLW_X4) {
			return 1;
	}
	return 0;
}

__attribute__((unused))
static int policy_check(struct pci_dev *pdev, struct cn_pcie_set *pcie_set, int checkbit)
{
	struct pci_bus *bus;
	u16 status, speed, current_width, linkcap;
	struct pci_dev *copy_pdev;
	struct pci_dev *down_pdev = NULL;
	int ret = 0;

	copy_pdev = pdev;
	down_pdev = pdev;
	for (bus = pdev->bus; !pci_is_root_bus(bus); bus = bus->parent) {
		pdev = bus->self;
		if (!pdev) {
			cn_dev_pcie_info(pcie_set, "pdev is null\n");
			return -1;
		}
		if (!is_pdev_slot(pdev)) {
			down_pdev = pdev;
			continue;
		}
		pcie_capability_read_word(pdev, PCI_EXP_LNKSTA, &status);
		speed = status & PCI_EXP_LNKSTA_CLS;
		current_width = status & PCI_EXP_LNKSTA_NLW;
		linkcap = status & PCI_EXP_LNKCAP_SLS;
		switch (checkbit) {
		case 1:
			if (less_than_g3X8(speed, current_width)) {

				cn_dev_pcie_err(pcie_set,
						"less than g3X8 PCIe Device BDF:%x:%x:%x the PCIe Device speed is %s current_width is %s\n current link capability is %s\n",
						pdev->bus->number, pdev->devfn >> 3,
						pdev->devfn & 0x7, PCIE_SPEED_STR(speed),
						PCIE_WIDTH_STR(current_width), PCIE_LINKCAP_STR(linkcap));
				cn_dev_pcie_err(pcie_set,
						"less than g3X8 MLU Device BDF:%x:%x:%x\n", copy_pdev->bus->number,
						copy_pdev->devfn >> 3, copy_pdev->devfn & 0x7);
				ret = 1;
			}
			break ;
		case 2:
			if (is_fault_link_slot(pdev, down_pdev, speed, current_width)) {
				cn_dev_pcie_warn(pcie_set, "slot BDF:%x:%x:%x is not correct speed %s, width %s\n",
						pdev->bus->number,  pdev->devfn >> 3, pdev->devfn & 0x7,
						PCIE_SPEED_STR(speed), PCIE_WIDTH_STR(current_width));
			}
			break;
		default:
				cn_dev_pcie_info(pcie_set, "not support this policy check %d\n", checkbit);
				break;
		}
		down_pdev = pdev;
	}

	return ret;
}

static inline u32 mlu_pci_dev_id(struct pci_dev *pdev)
{
	return ((pdev->bus->number << 8) | pdev->devfn);
}

static int cn_pci_sync_write_alloc(void *pcie_priv, int *sw_id, u64 flag_dev_pa)
{
	struct cn_pcie_set *pcie_set;

	pcie_set = (struct cn_pcie_set *)pcie_priv;

	if (!(pcie_set->ops->sync_write_alloc)) {
		cn_dev_pcie_err(pcie_set, "sync_write alloc function is NULL");
		return -1;
	}

	return pcie_set->ops->sync_write_alloc(pcie_set, sw_id, flag_dev_pa);
}

static void cn_pci_sync_write_trigger(void *pcie_priv, int sw_id, u32 flag_id, u32 val)
{
	struct cn_pcie_set *pcie_set;

	pcie_set = (struct cn_pcie_set *)pcie_priv;

	if (!(pcie_set->ops->sync_write_trigger)) {
		cn_dev_pcie_err(pcie_set, "sync_write trigger function is NULL");
		return;
	}

	pcie_set->ops->sync_write_trigger(pcie_set, sw_id, flag_id, val);
}

static void cn_pci_sync_write_free(void *pcie_priv, int sw_id)
{
	struct cn_pcie_set *pcie_set;

	pcie_set = (struct cn_pcie_set *)pcie_priv;

	if (!(pcie_set->ops->sync_write_free)) {
		cn_dev_pcie_err(pcie_set, "sync_write free function is NULL");
		return;
	}

	pcie_set->ops->sync_write_free(pcie_set, sw_id);
}

static void cn_pci_sync_write_info(void *pcie_priv,
				struct sync_write_info *sw_info, int *count)
{
	struct cn_pcie_set *pcie_set;

	pcie_set = (struct cn_pcie_set *)pcie_priv;

	if (!(pcie_set->ops->sync_write_info)) {
		cn_dev_pcie_err(pcie_set, "sync_write info function is NULL");
		return;
	}

	pcie_set->ops->sync_write_info(pcie_set, sw_info, count);
}

static void cn_pci_tcdp_qp0_wrhost_enable(void *pcie_priv)
{
	struct cn_pcie_set *pcie_set = (struct cn_pcie_set *)pcie_priv;

	if (pcie_set->ops->tcdp_qp0_wrhost_enable)
		pcie_set->ops->tcdp_qp0_wrhost_enable(pcie_set);
}

static void cn_pci_tcdp_qp0_wrhost_disable(void *pcie_priv)
{
	struct cn_pcie_set *pcie_set = (struct cn_pcie_set *)pcie_priv;

	if (pcie_set->ops->tcdp_qp0_wrhost_disable)
		pcie_set->ops->tcdp_qp0_wrhost_disable(pcie_set);
}

static int cn_pci_get_tcdp_able(void *pcie_priv)
{
	struct cn_pcie_set *pcie_set = (struct cn_pcie_set *)pcie_priv;

	return pcie_set->cfg.tcdp_able;
}

static u64 cn_pci_get_tcdp_host_buff(void *pcie_priv)
{
	struct cn_pcie_set *pcie_set = (struct cn_pcie_set *)pcie_priv;

	if (!pcie_set->ops->get_tcdp_host_buff)
		return 0;

	return pcie_set->ops->get_tcdp_host_buff(pcie_set);
}

static u64 cn_pci_get_tcdp_win_base(void *pcie_priv)
{
	struct cn_pcie_set *pcie_set = (struct cn_pcie_set *)pcie_priv;

	if (!pcie_set->ops->get_tcdp_win_base)
		return 0;

	return pcie_set->ops->get_tcdp_win_base(pcie_set);
}

static u64 cn_pci_get_tcdp_win_size(void *pcie_priv)
{
	struct cn_pcie_set *pcie_set = (struct cn_pcie_set *)pcie_priv;

	if (!pcie_set->ops->get_tcdp_win_size)
		return 0;

	return pcie_set->ops->get_tcdp_win_size(pcie_set);
}

static u64 cn_pci_get_linear_bar_bus_base(void *pcie_priv)
{
	struct cn_pcie_set *pcie_set = (struct cn_pcie_set *)pcie_priv;

	return pcie_set->linear_bar.resource->bus_base;
}

static u64 cn_pci_get_linear_bar_phy_base(void *pcie_priv)
{
	struct cn_pcie_set *pcie_set = (struct cn_pcie_set *)pcie_priv;

	return pcie_set->linear_bar.resource->phy_base;
}

static u64 cn_pci_get_linear_bar_size(void *pcie_priv)
{
	struct cn_pcie_set *pcie_set = (struct cn_pcie_set *)pcie_priv;

	return pcie_set->linear_bar.resource->size;
}

static u64 cn_pci_get_linear_bar_axi_base(void *pcie_priv)
{
	struct cn_pcie_set *pcie_set = (struct cn_pcie_set *)pcie_priv;

	return pcie_set->linear_bar.axi_addr;
}

static int cn_pci_tcdp_tx_dir_linear_bar_cfg(void *pcie_priv,
						int tx_card, int rx_card,
						u64 rx_liner_bar_bus_base,
						u64 rx_liner_bar_axi_base,
						u64 rx_liner_bar_size)
{
	struct cn_pcie_set *pcie_set = (struct cn_pcie_set *)pcie_priv;

	if (!pcie_set->ops->tcdp_tx_dir_linear_bar_cfg)
		return 0;

	return pcie_set->ops->tcdp_tx_dir_linear_bar_cfg(pcie_set,
						tx_card, rx_card,
						rx_liner_bar_bus_base,
						rx_liner_bar_axi_base,
						rx_liner_bar_size);
}

static u64 cn_pci_linear_bar_do_iommu_remap(void *pcie_priv_src, void *pcie_priv_dst, int card_id, int rcard_id)
{
	struct cn_pcie_set *pcie_set_src = (struct cn_pcie_set *)pcie_priv_src;
	struct cn_pcie_set *pcie_set_dst = (struct cn_pcie_set *)pcie_priv_dst;

	if (!pcie_set_src->ops->linear_bar_do_iommu_remap)
		return 0;

	return pcie_set_src->ops->linear_bar_do_iommu_remap(pcie_set_src, pcie_set_dst, card_id, rcard_id);
}

static u64 cn_pci_tcdp_win_base_do_iommu_remap(void *pcie_priv_src, void *pcie_priv_dst, int card_id, int rcard_id)
{
	struct cn_pcie_set *pcie_set_src = (struct cn_pcie_set *)pcie_priv_src;
	struct cn_pcie_set *pcie_set_dst = (struct cn_pcie_set *)pcie_priv_dst;

	if (!pcie_set_src->ops->tcdp_win_base_do_iommu_remap)
		return 0;

	return pcie_set_src->ops->tcdp_win_base_do_iommu_remap(pcie_set_src, pcie_set_dst, card_id, rcard_id);
}

static u32 cn_pci_get_device_ko_bootinfo(void *pcie_priv)
{
	// use reg 0x3500 saving device side ko status
	return cn_pci_reg_read32(pcie_priv, 0x3500);
}

static int cn_pci_enable_sriov(void *pcie_priv, int num_of_vf)
{
	int ret;
	struct cn_pcie_set *pcie_set = (struct cn_pcie_set *)pcie_priv;

	ret = cn_pci_sriov_configure(pcie_set->pdev, num_of_vf);
	if (ret != num_of_vf) {
		cn_dev_pcie_err(pcie_set, "enable sriov failed");
		return -1;
	}

	cn_dev_pcie_info(pcie_set, "enable sriov success, num_of_vf:%d", num_of_vf);

	return 0;
}

static int cn_pci_disable_sriov(void *pcie_priv)
{
	int ret;
	struct cn_pcie_set *pcie_set = (struct cn_pcie_set *)pcie_priv;

	ret = cn_pci_sriov_configure(pcie_set->pdev, 0);
	if (ret < 0) {
		cn_dev_pcie_err(pcie_set, "disable sriov failed");
		return -1;
	}

	cn_dev_pcie_info(pcie_set, "disable sriov success");

	return 0;
}

static int cn_pci_is_sriov_enable(void *pcie_priv)
{
	struct cn_pcie_set *pcie_set = (struct cn_pcie_set *)pcie_priv;
	struct pci_dev *pdev = pcie_set->pdev;
	int sriov;
	u16 num_VFs;

	sriov = pci_find_ext_capability(pdev, PCI_EXT_CAP_ID_SRIOV);
	if (!sriov)
		return -1;

	pci_read_config_word(pdev, sriov + PCI_SRIOV_NUM_VF, &num_VFs);

	return (num_VFs == 0) ? 0 : 1;
}

static struct cn_core_set *cn_pci_get_core_set_via_dev(struct device *dev)
{
	struct cn_pcie_set *pcie_set;

	pcie_set = dev_get_drvdata(dev);
	if (!pcie_set)
		return NULL;

	if (!pcie_set->bus_set)
		return NULL;

	return pcie_set->bus_set->core;
}

static int cn_pci_get_pcie_dfx(void *pcie_priv, char **inner_buff, long *length)
{
	struct cn_pcie_set *pcie_set = (struct cn_pcie_set *)pcie_priv;

	if (pcie_set->ops->get_dfx)
		return pcie_set->ops->get_dfx(pcie_set, inner_buff, length);

	return 0;
}

static int cn_pci_pll_irq_sts_dump(void *pcie_priv)
{
	struct cn_pcie_set *pcie_set = (struct cn_pcie_set *)pcie_priv;

	if (pcie_set->ops->pll_irq_sts_dump)
		return pcie_set->ops->pll_irq_sts_dump(pcie_set);

	return 0;
}

static struct bus_ops pci_bus_ops = {
	.dma = cn_pci_dma,
	.dma_remote = cn_pci_dma_remote,
	.dma_async = cn_pci_dma_async,
	.dma_kernel = cn_pci_dma_kernel,
	.dma_cfg = cn_pci_dma_cfg,
	.dma_kernel_cfg = cn_pci_dma_kernel_cfg,
	.boot_image = cn_pci_boot_image,
	.check_image = cn_pci_check_image,
	.dma_p2p_exchange = cn_pci_dma_p2p_exchange,
	.dma_p2p = cn_pci_dma_p2p,
	.dma_p2p_async = cn_pci_dma_p2p_async,
	.dma_abort = cn_pci_dma_abort,
	.dma_async_message_process = cn_pci_dma_async_message_process,
	.dma_af_ctrl = cn_pci_dma_af_ctrl,
	.dma_des_set = cn_pci_dma_des_set,
	.force_p2p_xchg = cn_pci_force_p2p_xchg,
	.dma_p2p_able = cn_pci_dma_p2p_able,
	.get_p2p_able_info = cn_pci_get_p2p_able_info,
	.get_p2pshm_info = cn_pci_get_p2pshm_info,
	.get_dma_info = cn_pci_get_dma_info,
	.get_bar_info = cn_pci_get_bar_info,
	.copy_to_usr_fromio = cn_pci_copy_to_usr_fromio,
	.copy_from_usr_toio = cn_pci_copy_from_usr_toio,
	.get_async_htable = cn_pci_get_async_htable,
	.mem_read32 = cn_pci_mem_read32,
	.mem_write32 = cn_pci_mem_write32,
	.mem_read64 = cn_pci_mem_read64,
	.mem_write64 = cn_pci_mem_write64,
	.reg_write32 = cn_pci_reg_write32,
	.reg_read32 = cn_pci_reg_read32,
	.bar_copy_h2d = cn_pci_bar_write,
	.bar_copy_d2h = cn_pci_bar_read,
	.mem_mb = cn_pci_mb,
	.check_available = cn_pci_check_available,
	.get_mem_cnt = cn_pci_get_mem_cnt,
	.get_mem_base = cn_pci_get_mem_base,
	.get_mem_size = cn_pci_get_mem_size,
	.get_mem_phyaddr = cn_pci_get_mem_phyaddr,
	.get_mem_virtaddr = cn_pci_get_mem_virtaddr,
	.get_mem_type = cn_pci_get_mem_type,
	.get_device_addr = cn_pci_get_device_addr,
	.get_reg_size = cn_pci_get_reg_size,
	.get_reg_base = cn_pci_get_reg_base,
	.get_reg_phyaddr = cn_pci_get_reg_phyaddr,
	.set_cspeed = cn_pci_set_cspeed,
	.enable_irq = cn_pci_enable_irq,
	.disable_irq = cn_pci_disable_irq,
	.disable_all_irqs = cn_pci_disable_all_irqs,
	.register_interrupt = cn_pci_register_interrupt,
	.unregister_interrupt = cn_pci_unregister_interrupt,
	.interrupt_info = cn_pci_interrupt_info,
	.get_irq_by_desc = cn_pci_get_irq_by_desc,
	.show_info = cn_pci_show_info,
	.debug_dump_reg = cn_pci_debug_dump_reg,
	.get_dev = cn_pci_get_dev,
	.get_vf_dev = cn_pci_get_vf_dev,
	.get_bus_info = cn_pci_get_info,
	.get_pci_virtfn_bdf_info = cn_pci_get_virtfn_bdf_info,
	.get_isr_type = cn_pci_get_isr_type,
	.get_pcie_fw_info = cn_pci_get_pcie_fw_info,
	.get_bus_lnkcap = cn_pci_get_lnkcap,
	.get_bus_curlnk = cn_pci_get_curlnk,
	.get_vf_idx = cn_pci_get_vf_idx,
	.get_bus_bdf = cn_pci_get_bdf,
	.get_current_bdf = cn_pci_get_current_bdf,
	.set_bus_bdf = cn_pci_set_bdf,
	.post_init = cn_pci_init,
	.post_exit = cn_pci_exit_cb,
	.late_init = cn_pci_late_init,
	.late_exit = cn_pci_late_exit_cb,
	.dma_stop = cn_pci_dma_stop,
	.dma_pre_restart = cn_pci_dma_pre_restart,
	.set_bus = cn_pci_set_bus,
	.dma_memset = pci_dma_memset,
	.dma_memset_async = pci_dma_memset_async,
	.outbound_size = cn_pci_get_outbound_size,
	.outbound_cnt = cn_pci_get_outbound_cnt,
	.get_outbound_pages = cn_pci_get_outbound_pages,
	.outbound_able = cn_pci_get_outbound_able,
	.pcie_sram_able = cn_pci_get_pcie_sram_able,
	.sync_write_able = cn_pci_get_sync_write_able,
	.heartbeat_cnt = cn_pci_get_heartbeat_cnt,
	.soft_retry_cnt = cn_pci_get_soft_retry_cnt,
	.get_async_proc_info = cn_pci_get_async_proc_info,
	.get_dma_channel_info = cn_pci_get_dma_channel_info,
	.get_pcie_atomicop_support = cn_pci_get_atomicop_support,
	.get_pcie_atomicop_info = cn_pci_get_atomicop_info,
	.get_p2p_exchg_cnt = cn_pci_get_p2p_exchg_cnt,
	.get_linear_bar_offset = cn_pci_get_linear_bar_offset,
	.get_device_ko_bootinfo = cn_pci_get_device_ko_bootinfo,
	/* Add DMA Error Inject flag handle function */
	.set_dma_err_inject_flag = cn_pci_set_dma_err_inject_flag,
	/* sync write function*/
	.sync_write_alloc = cn_pci_sync_write_alloc,
	.sync_write_trigger = cn_pci_sync_write_trigger,
	.sync_write_free = cn_pci_sync_write_free,
	.sync_write_info = cn_pci_sync_write_info,
	/* data outbound function*/
	.get_dob_win_info = cn_pci_get_dob_win_info,
	.dob_win_alloc = cn_pci_dob_win_alloc,
	.dob_win_free = cn_pci_dob_win_free,
	.get_dob_iova = cn_pci_get_dob_iova,
	/* tcdp */
	.get_tcdp_able = cn_pci_get_tcdp_able,
	.get_tcdp_host_buff = cn_pci_get_tcdp_host_buff,
	.get_tcdp_win_base = cn_pci_get_tcdp_win_base,
	.get_tcdp_win_size = cn_pci_get_tcdp_win_size,
	.tcdp_link_on_able = cn_pci_tcdp_link_on_able,
	.tcdp_qp0_wrhost_enable = cn_pci_tcdp_qp0_wrhost_enable,
	.tcdp_qp0_wrhost_disable = cn_pci_tcdp_qp0_wrhost_disable,
	.get_linear_bar_bus_base = cn_pci_get_linear_bar_bus_base,
	.get_linear_bar_phy_base = cn_pci_get_linear_bar_phy_base,
	.get_linear_bar_size = cn_pci_get_linear_bar_size,
	.get_linear_bar_axi_base = cn_pci_get_linear_bar_axi_base,
	.tcdp_tx_dir_linear_bar_cfg = cn_pci_tcdp_tx_dir_linear_bar_cfg,
	.linear_bar_do_iommu_remap = cn_pci_linear_bar_do_iommu_remap,
	.tcdp_win_base_do_iommu_remap = cn_pci_tcdp_win_base_do_iommu_remap,
	/* mim */
	.enable_sriov = cn_pci_enable_sriov,
	.disable_sriov = cn_pci_disable_sriov,
	.is_sriov_enable = cn_pci_is_sriov_enable,
	.get_core_set_via_dev = cn_pci_get_core_set_via_dev,

	/*debug report*/
	.get_pcie_dfx = cn_pci_get_pcie_dfx,
	.pll_irq_sts_dump = cn_pci_pll_irq_sts_dump,
};

/*
 *  if private func point not NULL
 *  use private func point overwrite public func point
 */

static struct cn_pcie_set *
pcie_set_init(struct pci_dev *pdev,
				const struct pci_device_id *id, u64 mlu_id)
{
	struct cn_pcie_set *new, *phys_pcie_set;
	struct cn_pci_info *info = (struct cn_pci_info *)id->driver_data;

	new = devm_kzalloc(&pdev->dev, sizeof(*new), GFP_KERNEL);
	if (!new)
		return NULL;

	new->pdev = pdev;
	new->bdf = mlu_pci_dev_id(pdev);
	new->idx = cn_get_mlu_idx(new->bdf);
	if (pdev->is_virtfn) {
		phys_pcie_set = dev_get_drvdata(&pdev->physfn->dev);
		cn_mim_notify_vf_status(new->bdf, phys_pcie_set->bdf);
	}
	if (!cn_is_mim_en_bdf(new->bdf) || !pdev->is_virtfn) {
		sprintf(new->core_name, "Card%d", new->idx);
	} else {
		phys_pcie_set = dev_get_drvdata(&pdev->physfn->dev);
		sprintf(new->core_name, "Card%d-MI%d", phys_pcie_set->idx,
		cn_pci_get_vf_idx((void *)phys_pcie_set, (void *)new) + 1);
	}

	dev_set_drvdata(&pdev->dev, new);

	switch(mlu_id) {
	case MLUID_590:
	case MLUID_590V:
	case MLUID_580:
	case MLUID_580V:
		new->id = mlu_id;
		break;
	case MLUID_560:
	case MLUID_570:
		new->id = MLUID_580;
		break;
	case MLUID_560V:
	case MLUID_570V:
		new->id = MLUID_580V;
		break;
	case MLUID_585:
		new->id = MLUID_590;
		break;
	case MLUID_585V:
		new->id = MLUID_590V;
		break;
	default:
		cn_dev_err("MLU ID wrong, driver need add new type");
		return NULL;
	}

	sprintf(&new->dev_name[0], info->dev_name);

	new->state = PCIE_STATE_PRE_INIT;
	new->node = pcibus_to_node(pdev->bus);

	cn_dev_affinity_init(&new->node);

	init_waitqueue_head(&new->dma_set.task_suspend_wq);

	return new;
}

static void pcie_set_exit(struct cn_pcie_set *pcie_set)
{
	struct pci_dev *pci_dev = pcie_set->pdev;

	devm_kfree(&pci_dev->dev, pcie_set);
	dev_set_drvdata(&pci_dev->dev, NULL);
}

/**
 * cn_pci_probe()
 *
 * @pdev: pci device pointer
 * @id: pointer to table of device id/id's.
 *
 * Description: This probing function gets called for all PCI devices which
 * match the ID table and are not "owned" by other driver yet. This function
 * gets passed a "struct pci_dev *" for each device whose entry in the ID table
 * matches the device. The probe functions returns zero when the driver choose
 * to take "ownership" of the device or an error code(-ve no) otherwise.
 */
static int cn_pci_probe(struct pci_dev *pdev, const struct pci_device_id *id)
{
	struct cn_pci_info *info = (struct cn_pci_info *)id->driver_data;
	struct cn_pcie_set *pcie_set;
	struct cn_bus_set *bus_set;
	int ret = 0;
	u8 type = 0x0;
	u64 mlu_id = (((u64)id->vendor)|(((u64)id->device) << 16));

	if (pdev->is_virtfn && !cn_host_vf_enable()) {
		pcie_set = dev_get_drvdata(&pdev->physfn->dev);
		if (!pcie_set)
			return -ENOMEM;

		if (cn_is_mim_en(pcie_set->bus_set->core)) {
			if (!cn_dm_is_mim_mode_enable(pcie_set->bus_set->core))
				return 0;
		}
	}

	pcie_set = pcie_set_init(pdev, id, mlu_id);
	if (!pcie_set)
		return -ENOMEM;

	ret = cn_pci_pre_init(pcie_set);
	if (ret)
		goto pcie_set_exit;

	bus_set = cn_bus_set_init((void *)pcie_set, &pdev->dev, &pci_bus_ops, info->setup,
			info->pre_init, info->pre_exit, info->get_resource);
	if (!bus_set) {
		cn_dev_pcie_err(pcie_set, "cn_bus_set_init failed\n");
		goto pre_exit;
	}

	pcie_set->bus_set = bus_set;
	ret = cn_bus_probe(bus_set, mlu_id, type, pcie_set->idx);
	if (ret) {
		cn_dev_pcie_err(pcie_set, "cn_bus_probe failed\n");
		goto bus_set_exit;
	}
	return 0;

bus_set_exit:
	pcie_set->bus_set = NULL;
	cn_bus_set_exit(bus_set, &pdev->dev);
pre_exit:
	cn_pci_pre_exit(pcie_set);
pcie_set_exit:
	pcie_set_exit(pcie_set);
	return ret;
}

/**
 * cn_pci_remove()
 *
 * @pdev: platform device pointer
 * Description: this function calls the main to free the pci resources
 * and releases the PCI resources.
 */
static void cn_pci_remove(struct pci_dev *pdev)
{
	struct cn_pcie_set *pcie_set;
	struct cn_bus_set *bus_set;

	pcie_set = dev_get_drvdata(&pdev->dev);
	if (pcie_set == NULL)
		return;

	cn_pci_sriov_cfg_deinit(pcie_set);

	bus_set = pcie_set->bus_set;
	if (bus_set) {
		cn_bus_remove(bus_set, pcie_set->id);
		cn_bus_set_exit(bus_set, &pdev->dev);
	}
	cn_pci_pre_exit(pcie_set);
	pcie_set_exit(pcie_set);
}

static int cn_pci_suspend(struct pci_dev *pdev, pm_message_t state)
{
	return 0;
}

static int cn_pci_resume(struct pci_dev *pdev)
{
	return 0;
}

#if KERNEL_VERSION(3, 0, 0) < LINUX_VERSION_CODE
static int cn_pci_sriov_mem_deinit(struct cn_pcie_set *pcie_set);


static int cn_pci_sriov_mem_init(struct cn_pcie_set *pcie_set, int num_vf)
{
	int i;
	void *domain;
	struct cn_core_set *core = pcie_set->bus_set->core;

	pcie_set->nums_vf = num_vf;

	pcie_set->sriov = cn_kcalloc(num_vf, sizeof(struct cn_pci_sriov), GFP_KERNEL);
	if (!pcie_set->sriov) {
		cn_dev_pcie_err(pcie_set, "Malloc cn_pci_sriov failed\n");
		return -1;
	}

	for (i = 0; i < num_vf; i++) {
		domain = cn_dm_get_domain(core, DM_FUNC_VF0 + i);
		if (!domain) {
			cn_dev_pcie_err(pcie_set, "VF:%d get domain fail\n", i);
			goto err_free;
		}

		pcie_set->sriov[i].sriov_dm_ops.init = cn_pci_sriov_init;
		pcie_set->sriov[i].sriov_dm_ops.exit = cn_pci_sriov_exit;
		pcie_set->sriov[i].sriov_dm_ops.reinit = cn_pci_sriov_reinit;
		pcie_set->sriov[i].sriov_dm_ops.stop = cn_pci_sriov_exit;
		pcie_set->sriov[i].domain = domain;
		pcie_set->sriov[i].pcie_set = pcie_set;
		pcie_set->sriov[i].vf_id = i;
		if (pcie_set->ops->sriov_pre_init)
			pcie_set->ops->sriov_pre_init(&pcie_set->sriov[i]);
	}

	dm_register_ops_kernel(core->domain_set, DM_FUNC_VF, PCI,
				&pcie_set->sriov[0].sriov_dm_ops, pcie_set);

	return 0;
err_free:
	if (pcie_set->sriov) {
		cn_kfree(pcie_set->sriov);
		pcie_set->sriov = NULL;
	}
	return -1;
}

static int cn_pci_sriov_mem_deinit(struct cn_pcie_set *pcie_set)
{
	struct cn_core_set *core;
	int i;

	for (i = 0; i < pcie_set->nums_vf; i++) {
		if (!(pcie_set->ops->sriov_later_exit)) {
			cn_dev_pcie_err(pcie_set,
					"sriov_later_exit function is NULL");
			return -EINVAL;
		}
		pcie_set->ops->sriov_later_exit(&pcie_set->sriov[i]);
	}

	if (pcie_set->sriov)
		cn_kfree(pcie_set->sriov);

	pcie_set->sriov = NULL;
	pcie_set->nums_vf = 0;
	if (!pcie_set->bus_set || !pcie_set->bus_set->core) {
		cn_dev_pcie_err(pcie_set, "Core or bus_set is empty\n");
		return -EINVAL;
	}
	core = pcie_set->bus_set->core;
	dm_unregister_ops_kernel(core->domain_set, DM_FUNC_VF, PCI);

	return 0;
}

static int cn_pci_sriov_cfg_init(struct cn_pcie_set *pcie_set, int numvfs)
{
	int ret;

	if (!(pcie_set && numvfs)) {
		return -1;
	}

	ret = cn_dm_sync_vfs_cfg(pcie_set->bus_set->core, numvfs);
	if (ret < 0)
		return ret;

	if (cn_pci_sriov_mem_init(pcie_set, numvfs)) {
		cn_dev_pcie_err(pcie_set, "Failed to configure sriov");
		return -1;
	}

	pci_enable_sriov(pcie_set->pdev, numvfs);

	return numvfs;
}

static int cn_pci_sriov_cfg_deinit(struct cn_pcie_set *pcie_set)
{
	if (pcie_set && pcie_set->bus_set->core) {
		if (cn_is_mim_en(pcie_set->bus_set->core) && pcie_set->nums_vf > 0) {
			cn_dm_cancel_vfs_cfg(pcie_set->bus_set->core);
			pci_disable_sriov(pcie_set->pdev);
			cn_pci_sriov_mem_deinit(pcie_set);
		}
	}

	return 0;
}

static int cn_pci_sriov_configure(struct pci_dev *pdev, int numvfs)
{
	struct cn_pcie_set *pcie_set = dev_get_drvdata(&pdev->dev);

	if (!(pcie_set->ops->sriov_support &&
		pcie_set->ops->sriov_support(pcie_set))) {
		cn_dev_pcie_err(pcie_set, "This card don't support sriov");
		return -1;
	}

	if (numvfs > 0) {
		return cn_pci_sriov_cfg_init(pcie_set, numvfs);
	}

	if (cn_core_vf_unload(pcie_set->bus_set->core)) {
		return -1;
	}

	return cn_pci_sriov_cfg_deinit(pcie_set);
}
#endif

int shutdown(struct cn_core_set *core);
static void cn_pci_shutdown(struct pci_dev *pdev)
{
	struct cn_pcie_set *pcie_set;
	struct cn_core_set *core;

	pcie_set = dev_get_drvdata(&pdev->dev);
	if (!pcie_set)
		return;

	core = pcie_set->bus_set->core;

	if (!cn_core_is_vf(core)) {
		shutdown(core);
		cn_dev_pcie_info(pcie_set, "set arm shutdown");
	} else {
		cn_pci_remove(pdev);
	}
}

static struct pci_driver cn_pci_sriov_driver = {
	.name = DRV_MODULE_NAME,
	.id_table = cn_pci_ids_mlu590,
	.probe = cn_pci_probe,
	.remove = cn_pci_remove,
	.suspend = cn_pci_suspend,
	.resume = cn_pci_resume,
	.err_handler = &cn_pci_err_handler,
	.shutdown = cn_pci_shutdown,
#if KERNEL_VERSION(3, 0, 0) < LINUX_VERSION_CODE
	.sriov_configure = cn_pci_sriov_configure,
#endif
};

static const struct pci_device_id cn_pci_mlu500_tbl[] = {
	{ PCI_DEVICE(cambricon_dm_VID, CN_C50_DID) },
	{ PCI_DEVICE(cambricon_dm_VID, CN_C50_S_DID) },
	{ PCI_DEVICE(cambricon_dm_VID, CN_C50_M_DID) },
	{ PCI_DEVICE(cambricon_dm_VID, CN_C50_L_DID) },
	{ PCI_DEVICE(cambricon_dm_VID, CN_C50_T_DID) },
	{ 0 }
};

static const struct pci_device_id cn_pci_mlu580_tbl[] = {
	{ PCI_DEVICE(cambricon_dm_VID, CN_C50_M_DID) },
	{ 0 }
};

#define GBO                             (0x2000) /*gic base address offset in bar0*/
#define SUB_GBO                         (0x3000) /*gic base address sub offset in bar0*/
#define PF_GIC_INFO_REG_0               (GBO + SUB_GBO + 0x100)
#define PF_GIC_INFO_REG_1               (GBO + SUB_GBO + 0x104)
#define PF_GIC_INFO_REG_4               (GBO + SUB_GBO + 0x110)
//reset register begin
#define TOP_SOURTH_1_CSR		0x00600000
#define	TOP_SOUTH_1_DATA_MHR_IDLE	(TOP_SOURTH_1_CSR + 0x10)
#define TOP_SOUTH_1_DATA_MHR_REQ	(TOP_SOURTH_1_CSR + 0x18)

#define PCI_CLASS_PROCESSING_ACCEL 0x1200

static int pci_device_reset(void)
{
	struct pci_dev *pci_dev = NULL;
	void __iomem *bar0_base;
	unsigned long bar0_phy_base;
	u32 reg, reg1_val = 0x0, reg4_val = 0x0;
	int timeout = 0;

	while ((pci_dev = pci_get_class(PCI_CLASS_PROCESSING_ACCEL << 8, pci_dev)) != NULL) {
		if (!pci_match_id(cn_pci_mlu500_tbl, pci_dev))
			continue;
		//pr_info("find mlu590 device\n");
		if (pci_enable_device(pci_dev))
			return -EIO;
		bar0_phy_base = pci_resource_start(pci_dev, 0);
		bar0_base = ioremap(bar0_phy_base, pci_resource_len(pci_dev, 0));
		if (!bar0_base) {
			pr_info("Failed to ioremap PCI memory\n");
			pci_disable_device(pci_dev);
			return -EIO;
		}
		//get soft reset capability
		//#define PF_GIC_INFO_REG_0	(GBO + SUB_GBO + 0x100)
		//#define PF_GIC_INFO_REG_1	(GBO + SUB_GBO + 0x104)
		reg1_val = ioread32(bar0_base + PF_GIC_INFO_REG_1);
		reg4_val = ioread32(bar0_base + PF_GIC_INFO_REG_4);

		reg1_val &= 0x1;
		reg4_val &= 0x1;

		if (reg1_val == 0x1 && reg4_val == 0x1) {
			if (pci_match_id(cn_pci_mlu580_tbl, pci_dev)) {
				//step1: raise data master mhr req
				reg = ioread32(bar0_base + TOP_SOUTH_1_DATA_MHR_REQ);
				iowrite32(reg | 0x100, bar0_base + TOP_SOUTH_1_DATA_MHR_REQ);
				udelay(100);
				//step2: wait mhr bus idle
				while (timeout < 1000) {
					if ((ioread32(bar0_base + TOP_SOUTH_1_DATA_MHR_IDLE) & 0x100) == 0x100)
						break;
					timeout++;
					udelay(100);
				}
				if (timeout >= 1000) {
					if ((ioread32(bar0_base + TOP_SOUTH_1_DATA_MHR_IDLE) & 0x100) != 0x100) {
						pr_err("Data Mhr Bus Busy! id :%#x", TOP_SOUTH_1_DATA_MHR_IDLE);
						pr_err("%#x != 0x100, please reset",
								ioread32(bar0_base + TOP_SOUTH_1_DATA_MHR_IDLE));
					}
					iounmap(bar0_base);
					pci_disable_device(pci_dev);
					return -1;
				}
				udelay(100);
			}
			//send a reset request
			//pr_info("The devcie will be reset\n");
			iowrite32(0x1, bar0_base + PF_GIC_INFO_REG_0);

		} else {
			pr_debug("no support full chip reset\n");
		}
		iounmap(bar0_base);
		pci_disable_device(pci_dev);
	}

	return 0;
}

int cn_pci_drv_init_mlu500(void)
{
	pci_device_reset();

	return pci_register_driver(&cn_pci_sriov_driver);
}

void cn_pci_drv_exit_mlu500(void)
{
	pci_unregister_driver(&cn_pci_sriov_driver);
}

static void *cn_pci_domain_init(const void *cfg, void *pcie_priv)
{
	struct cn_pcie_set *pcie_set = pcie_priv;

	if (pcie_set->state == PCIE_STATE_NORMAL)
		return pcie_priv;

	if (pcie_set->state != PCIE_STATE_SUSPEND) {
		cn_dev_pcie_err(pcie_set, "state:%d", pcie_set->state);
		return pcie_priv;
	}

	__sync_lock_test_and_set(&pcie_set->state, PCIE_STATE_NORMAL);
	wake_up(&pcie_set->dma_set.task_suspend_wq);

	return pcie_priv;
}

static int cn_pci_domain_exit(void *pcie_priv)
{
	if (!pcie_priv)
		return 0;

	cn_pci_dma_suspend(pcie_priv);

	return 0;
}

static int cn_pci_guest_save_prepare(void *pcie_priv)
{
	struct cn_pcie_set *pcie_set = pcie_priv;

	if (!pcie_priv) {
		cn_dev_pcie_err(pcie_set, "pcie_priv is NULL");
		return -EINVAL;
	}

	cn_pci_dma_suspend(pcie_priv);

	return 0;
}

static int cn_pci_guest_restore_complete(void *pcie_priv)
{
	struct cn_pcie_set *pcie_set = pcie_priv;

	if (!pcie_priv) {
		cn_dev_pcie_err(pcie_set, "pcie_priv is NULL");
		return -EINVAL;
	}

	if (pcie_set->state == PCIE_STATE_NORMAL)
		return 0;

	__sync_lock_test_and_set(&pcie_set->state, PCIE_STATE_NORMAL);
	wake_up(&pcie_set->dma_set.task_suspend_wq);

	return 0;
}

static void *cn_pci_sriov_init(const void *cfg, void *pcie_priv)
{
	struct cn_pcie_set *pcie_set = pcie_priv;
	int vf;

	vf = cn_dm_get_vf_func_id(cfg);
	if ((!pcie_set) || (vf < 0) || (vf >= pcie_set->nums_vf))
		return NULL;

	cn_pci_dma_suspend(pcie_priv);

	if (!(pcie_set->ops->sriov_vf_init)) {
		cn_dev_pcie_err(pcie_set, "sriov_vf_init is NULL");
		return NULL;
	}
	pcie_set->ops->sriov_vf_init(&pcie_set->sriov[vf]);

	if (pcie_set->dma_set.dma_phy_channel_mask) {
		__sync_lock_test_and_set(&pcie_set->state, PCIE_STATE_NORMAL);
		wake_up(&pcie_set->dma_set.task_suspend_wq);
	}

	return (void *)(&pcie_set->sriov[vf]);
}

static void *cn_pci_sriov_reinit(const void *cfg, void *pcie_priv)
{
	struct cn_pcie_set *pcie_set = pcie_priv;
	void *ret;
	int vf;

	vf = cn_dm_get_vf_func_id(cfg);
	ret = cn_pci_sriov_init(cfg, pcie_priv);

	cn_dev_pcie_info(pcie_set, "vf:%d PF channel_mask:%x",
		vf, pcie_set->dma_set.dma_phy_channel_mask);

	return ret;
}

static int cn_pci_sriov_exit(void *sriov)
{
	struct cn_pcie_set *pcie_set;

	if (!sriov)
		return 0;

	pcie_set = ((struct cn_pci_sriov *)sriov)->pcie_set;

	cn_pci_dma_suspend((void *)pcie_set);

	if (!(pcie_set->ops->sriov_vf_exit)) {
		cn_dev_pcie_err(pcie_set, "sriov_vf_exit is NULL");
		return -EINVAL;
	}
	pcie_set->ops->sriov_vf_exit((struct cn_pci_sriov *)sriov);

	if (pcie_set->dma_set.dma_phy_channel_mask) {
		__sync_lock_test_and_set(&pcie_set->state, PCIE_STATE_NORMAL);
		wake_up(&pcie_set->dma_set.task_suspend_wq);
	}

	cn_dev_pcie_info(pcie_set, "vf:%d PF channel_mask:%x",
		((struct cn_pci_sriov *)sriov)->vf_id, pcie_set->dma_set.dma_phy_channel_mask);

	return 0;
}
