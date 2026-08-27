#include <linux/kernel.h>
#include <linux/hash.h>
#include <linux/mutex.h>
#include <linux/mm.h>
#include <linux/vmalloc.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/dma-mapping.h>
#include <linux/sched.h>
#include <linux/ftrace.h>
#include <linux/delay.h>
#include <linux/mman.h>
#include <linux/spinlock.h>
#include <linux/version.h>
#if (KERNEL_VERSION(4, 11, 0) <= LINUX_VERSION_CODE)
#include <linux/sched/mm.h>
#endif
#include <linux/seq_file.h>
#include <asm/page.h>

#include "cndrv_debug.h"
#include "cndrv_monitor.h"
#include "cndrv_mm.h"
#include "cndrv_udvm.h"
#include "cndrv_monitor_usr.h"
#include "cndrv_pinned_mm.h"
#include "camb_mm_priv.h"
#include "cndrv_sbts.h"
#include "camb_mm.h"
#include "camb_udvm.h"
#include "camb_pinned_mem.h"
#include "camb_sg_split.h"
#include "cndrv_bus.h"/*dob*/
#include "camb_ob.h"
#include "camb_cp.h"

/*
 * common macro
 */
#define MIN_FREERAM_SIZE_BYTE		(1UL << 20) /*define the min freeram size as 10MB*/

#if USE_SPINLOCK
#define write_lock_my(x) do {\
	write_lock(x);\
} while (0)

#define write_unlock_my(x) do {\
	write_unlock(x);\
} while (0)

#define read_lock_my(x) do {\
	read_lock(x);\
} while (0)

#define read_unlock_my(x) do {\
	read_unlock(x);\
} while (0)
#else
#define write_lock_my(x) do {\
	down_write(x);\
} while (0)

#define write_unlock_my(x) do {\
	up_write(x);\
} while (0)

#define read_lock_my(x) do {\
	down_read(x);\
} while (0)

#define read_unlock_my(x) do { \
	up_read(x); \
} while (0)
#endif

#define SEARCH_RB_NODE_OPS_EQ(info_struct, addr_member, size_member, name) \
	static struct info_struct *search_##name##_rb_node_eq(struct rb_root *root,\
									dev_addr_t addr) \
{	\
	struct rb_node *__this_node = root->rb_node;	\
	struct info_struct *__this_info = NULL;			\
	while (__this_node) {							\
		__this_info = rb_entry(__this_node, struct info_struct, node);		\
		if (__this_info->addr_member > addr)		\
			__this_node = __this_node->rb_left;		\
		else if (__this_info->addr_member < addr) \
			__this_node = __this_node->rb_right;	\
		else										\
			return __this_info;						\
	}								\
	return NULL;					\
}

#define SEARCH_INFO_OPS_EQ(parent_struct, member_lock, member_root, info_struct, name) \
	static struct info_struct *search_##name##_eq(struct parent_struct *data,	\
											dev_addr_t vaddr) \
{		\
	struct info_struct *info = NULL;	\
	info = search_##name##_rb_node_eq(&data->member_root, vaddr);	\
	return info;	\
}
/*
 * pinned mem tree macro
 */
INSERT_RB_NODE_OPS(pinned_mem, kva_start, pinned_mem)
/* insert_pinned_mem */
INSERT_INFO_OPS(pinned_mem_mgmt, rb_blk_lock, rb_blk, pinned_mem, pinned_mem)

DELETE_RB_NODE_OPS(pinned_mem, pinned_mem)
/* delete_pinned_mem */
DELETE_INFO_OPS(pinned_mem_mgmt, rb_blk_lock, rb_blk, pinned_mem, pinned_mem)

SEARCH_RB_NODE_OPS(pinned_mem, kva_start, vm_size, pinned_mem)
/* search_pinned_mem */
SEARCH_INFO_OPS(pinned_mem_mgmt, rb_blk_lock, rb_blk, pinned_mem, pinned_mem)
#if 0
SEARCH_RB_NODE_OPS_EQ(pinned_mem, kva_start, vm_size, pinned_mem)
/* search_pinned_mem */
SEARCH_INFO_OPS_EQ(pinned_mem_mgmt, rb_blk_lock, rb_blk, pinned_mem, pinned_mem)
#endif
/*
 * pinned mem pid tree macro
 */
INSERT_RB_NODE_OPS(pinned_mem_task, task, pinned_mem_task)
/* insert_pinned_mem_task */
INSERT_INFO_OPS(pinned_mem_mgmt, rb_task_lock, rb_task, pinned_mem_task, pinned_mem_task)

DELETE_RB_NODE_OPS(pinned_mem_task, pinned_mem_task)
/* delete_pinned_mem_task */
DELETE_INFO_OPS(pinned_mem_mgmt, rb_task_lock, rb_task, pinned_mem_task, pinned_mem_task)

SEARCH_RB_NODE_OPS(pinned_mem_task, task, size, pinned_mem_task)
/* search_pinned_mem_task */
SEARCH_INFO_OPS(pinned_mem_mgmt, rb_task_lock, rb_task, pinned_mem_task, pinned_mem_task)

/*
 * pinned mem va tree macro
 */
INSERT_RB_NODE_OPS(pinned_mem_va, va_start, pinned_mem_va)
/* insert_pinned_mem_va */
INSERT_INFO_OPS(pinned_mem_task, rb_task_lock, rb_uva, pinned_mem_va, pinned_mem_va)

DELETE_RB_NODE_OPS(pinned_mem_va, pinned_mem_va)
/* delete_pinned_mem_va */
DELETE_INFO_OPS(pinned_mem_task, rb_task_lock, rb_uva, pinned_mem_va, pinned_mem_va)

SEARCH_RB_NODE_OPS(pinned_mem_va, va_start, vm_size, pinned_mem_va)
/* search_pinned_mem_va */
SEARCH_INFO_OPS(pinned_mem_task, rb_task_lock, rb_uva, pinned_mem_va, pinned_mem_va)

SEARCH_RB_NODE_OPS_EQ(pinned_mem_va, va_start, vm_size, pinned_mem_va)
/* search_pinned_mem_va */
SEARCH_INFO_OPS_EQ(pinned_mem_task, rb_task_lock, rb_uva, pinned_mem_va, pinned_mem_va)

#define __FIND_TREE_NODE_BY_TASK(tgid)        search_pinned_mem_task(&m_pinned_mem_root, (dev_addr_t)(tgid))
#define __FIND_TREE_NODE_BY_KVA(kva)              search_pinned_mem(&m_pinned_mem_root, kva)
/*#define __FIND_TREE_NODE_BY_KVA_EQ(kva)           search_pinned_mem_eq(&m_pinned_mem_root, kva)*/
#define __FIND_TREE_NODE_BY_UVA(pst_task, uva)    search_pinned_mem_va(pst_task, uva)
#define __FIND_TREE_NODE_BY_UVA_EQ(pst_task, uva) search_pinned_mem_va_eq(pst_task, uva)

/*tlinux not found PAGE_ALIGNED*/
#ifndef PAGE_ALIGNED
#define PAGE_ALIGNED(addr)      IS_ALIGNED((unsigned long)(addr), PAGE_SIZE)
#endif

struct hostmem_priv_data {
	spinlock_t task_lock;
	struct list_head task_list;
};

static struct hostmem_priv_data *get_hostmem_priv(struct file *fp)
{
	return (struct hostmem_priv_data *)cndev_get_hostmem_priv(fp);
}

/*
 * local variable definitions
 */
static struct pinned_mem_mgmt m_pinned_mem_root;

int check_si_meminfo(size_t size)
{
	struct sysinfo val;
	unsigned long freeram = 0;

	si_meminfo(&val);
	freeram = val.freeram * val.mem_unit;

	cn_dev_debug("allocate size:%#lx, freeram:%#lx, unit:%#x", size, freeram,
				 val.mem_unit);

	if ((long)(freeram - size) >= MIN_FREERAM_SIZE_BYTE)
		return 1;
	else
		return 0;
}

static void *__pinned_mem_vmap(struct page **pages, unsigned int count,
							   unsigned long flags, pgprot_t prot)
{
#if (KERNEL_VERSION(4, 7, 0) <= LINUX_VERSION_CODE)
	return vmap(pages, count, flags, prot);
#else
	struct vm_struct *area;
	unsigned long size;		/* In bytes */

	if (count > totalram_pages)
		return NULL;

	size = (unsigned long)count << PAGE_SHIFT;
	area = __get_vm_area(size, flags, VMALLOC_START, VMALLOC_END);
	if (!area)
		return NULL;

	if (cn_map_vm_area(area, prot, pages)) {
		vunmap(area->addr);
		return NULL;
	}

	return area->addr;
#endif
}

static unsigned int __get_page_count(struct pinned_mem *pst_blk)
{
	int i = 0;
	int page_count = 0;

	if (!pst_blk)
		return 0;

	for (i = 0; i < pst_blk->chunks; i++) {
		page_count += pst_blk->pages_cnt[i];
	}

	return page_count;
}

static int pinnde_mem_vmap(struct pinned_mem *pst_blk)
{
	unsigned int page_count = 0;

	if (!pst_blk)
		return -EINVAL;

	/* map to kernel space */
	page_count = __get_page_count(pst_blk);
	pst_blk->kva_start = (unsigned long)__pinned_mem_vmap(pst_blk->pages,
			page_count, VM_MAP, PAGE_KERNEL);

	if (!pst_blk->kva_start) {
		cn_dev_err("vmap failed page_count %d.", page_count);
		return -ENOMEM;
	}

	write_lock_my(&m_pinned_mem_root.rb_blk_lock);
	insert_pinned_mem(&m_pinned_mem_root, pst_blk);
	write_unlock_my(&m_pinned_mem_root.rb_blk_lock);

	return 0;
}

static struct vm_area_struct *
pinned_mem_find_vma(struct mm_struct *mm, unsigned long va, unsigned long size)
{
	struct vm_area_struct *vma = NULL;

	cn_mmap_write_lock(mm);
	vma = find_vma(mm, va);
	if (vma && vma->vm_start >= va && va + size <= vma->vm_end) {
		vma->vm_page_prot = vm_get_page_prot(vma->vm_flags);
		vma->vm_private_data = NULL;
		vma->vm_ops = &camb_vma_dummy_ops;
	} else if (vma) {
		cn_dev_err("va:%#lx %#lx %#lx size:%#lx is invalid.",
				va, vma->vm_start, vma->vm_end, size);
		vma = NULL;
	}
	cn_mmap_write_unlock(mm);

	return vma;
}

static int
pinned_vm_insert_pages(struct vm_area_struct *vma, unsigned long addr,
					   struct page **pages, unsigned long pgcount)
{
	unsigned int idx = 0;
	int err = -EINVAL;

	for (idx = 0; idx < pgcount; ++idx) {
		err = vm_insert_page(vma, addr + (PAGE_SIZE * idx), pages[idx]);
		if (err)
			break;
	}

	return err;
}

static int bad_address(void *p)
{
	unsigned long dummy = 0;

#if (KERNEL_VERSION(5, 8, 0) <= LINUX_VERSION_CODE)
	return get_kernel_nofault(dummy, p);
#else
	return probe_kernel_address((unsigned long *)p, dummy);
#endif
}

static struct pinned_mem_va *__find_pinned_mem_va(pid_t tgid, unsigned long va, bool is_equal)
{
	struct pinned_mem_va *pst_uva = NULL;
	struct pinned_mem_task *pst_task = NULL;

	pst_task = __FIND_TREE_NODE_BY_TASK(tgid);
	if (!pst_task) {
		goto out;
	}

	if (is_equal) {
		pst_uva = __FIND_TREE_NODE_BY_UVA_EQ(pst_task, va);
	} else {
		pst_uva = __FIND_TREE_NODE_BY_UVA(pst_task, va);
	}

out:
	return pst_uva;
}

static struct pinned_mem_va *find_pinned_mem_va(pid_t tgid, unsigned long va, bool is_equal)
{
	struct pinned_mem_va *pst_uva = NULL;

	read_lock_my(&m_pinned_mem_root.rb_task_lock);
	pst_uva = __find_pinned_mem_va(tgid, va, is_equal);
	read_unlock_my(&m_pinned_mem_root.rb_task_lock);

	return pst_uva;
}

#define PINNED_ORDER_MAX (10)
static int do_alloc_pinned_mem_pages(struct pinned_mem *pst_blk,
				unsigned long all_size, int nid)
{
	unsigned int last_page = 0;
	unsigned long pages_needed = 0;
	struct page **tmp_pages;
	int *tmp_index;
	int *tmp_index1;
	int chunks = 0;
	unsigned long tmp_size = 0;
	unsigned long minus_size = 0;

	if (!pst_blk)
		return -EINVAL;

	all_size = ALIGN(all_size, PAGE_SIZE);
	pages_needed = all_size >> PAGE_SHIFT;
	tmp_pages = cn_vmalloc(sizeof(struct page *) * pages_needed);
	if (!tmp_pages) {
		return -ENOMEM;
	}

	tmp_index = cn_vmalloc(sizeof(int) * pages_needed);
	if (!tmp_index) {
		cn_vfree(tmp_pages);
		return -ENOMEM;
	}

	while (tmp_size < all_size) {
		struct page *pages;
		int order;
		int i;

		minus_size = all_size - tmp_size;
		order = get_order(minus_size);
		/* Dont over allocate*/
		if ((PAGE_SIZE << order) > minus_size)
			order--;

		order = min(order, PINNED_ORDER_MAX);
		pages = NULL;
		while (!pages) {
			pages = alloc_pages_node(nid, GFP_KERNEL | __GFP_NOWARN |
						__GFP_NORETRY, order);
			if (pages)
				break;

			if (order == 0)
				goto failed_nomem;

			order--;
		}

		split_page(pages, order);

		for (i = 0; i < (1 << order); i++) {
			tmp_pages[last_page++] = &pages[i];
		}
		tmp_size += PAGE_SIZE << order;
		tmp_index[chunks++] = 1 << order;
	}

	tmp_index1 = cn_vmalloc(sizeof(int) * chunks);
	if (!tmp_index1)
		goto failed_nomem;

	memcpy(tmp_index1, tmp_index, sizeof(int) * chunks);
	cn_vfree(tmp_index);

	pst_blk->pages_cnt = tmp_index1;
	pst_blk->pages = tmp_pages;
	pst_blk->chunks = chunks;

	return 0;

failed_nomem:
	while (last_page--)
		__free_page(tmp_pages[last_page]);
	cn_vfree(tmp_pages);
	cn_vfree(tmp_index);
	return -ENOMEM;
}

static struct sg_table *
__create_sg_table_from_pinned(struct pinned_mem *pst_blk)
{
	struct sg_table *table = NULL;
	unsigned long total_size = PAGE_ALIGN(pst_blk->vm_size);
	int ret = 0, cnt = 0, i = 0;

	table = cn_kzalloc(sizeof(struct sg_table), GFP_KERNEL);
	if (!table) {
		cn_dev_err("alloc sg_table failed.");
		return ERR_PTR(-ENOMEM);
	}

	for (i = 0; i < pst_blk->chunks; i++)
		cnt += pst_blk->pages_cnt[i];

	ret = cn_sg_alloc_table_from_pages(table, pst_blk->pages, cnt, 0,
			total_size, GFP_KERNEL);
	if (ret) {
		cn_kfree(table);
		cn_dev_err("set sg table fail.");
		return ERR_PTR(-ENOMEM);
	}

	cn_sg_clear_offset(table->sgl);
	return table;
}


static int alloc_pinned_mem_pages_node(struct pinned_mem *pst_blk,
								unsigned long all_size, int node)
{
	return do_alloc_pinned_mem_pages(pst_blk, all_size, node);
}

static int
alloc_pinned_mem_pages(struct pinned_mem *pst_blk, unsigned long all_size)
{
	/* input NUMA_NO_NODE means to alloc_pages */
	return do_alloc_pinned_mem_pages(pst_blk, all_size, NUMA_NO_NODE);
}

static void free_pinned_mem_pages(struct pinned_mem *pst_blk)
{
	int page_cnt = 0;
	int i;

	if (!pst_blk)
		goto out;

	page_cnt = __get_page_count(pst_blk);

	if (pst_blk->type == CN_HOSTALLOC_TYPE_REGISTER) {
		for (i = 0; i < page_cnt; i++) {
			/*for __register_uva_to_pinned_mem of cn_get_user_pages*/
			put_page(pst_blk->pages[i]);
		}

		/*CN_MEMHOSTALLOC_REGISTER of pst_blk no need to __free_page*/
		page_cnt = 0;
	}

	while (page_cnt--) {
		__free_page(pst_blk->pages[page_cnt]);
	}

	cn_vfree(pst_blk->pages);
	cn_vfree(pst_blk->pages_cnt);

out:
	return;
}

static struct pinned_mem *
alloc_pinned_mem_node(CN_HOSTALLOC_TYPE type, unsigned long va_start,
					  unsigned long total_size, int node)
{
	struct pinned_mem *pst_blk = NULL;
	int ret = 0;

	pst_blk = cn_kzalloc(sizeof(struct pinned_mem), GFP_KERNEL);
	if (!pst_blk) {
		cn_dev_err("Kmalloc pinned_mem failed.");
		goto out;
	}

	pst_blk->type = type;
	atomic_set(&pst_blk->ref_cnt, 0);
	atomic_set(&pst_blk->k_rcnt, 0);
	INIT_LIST_HEAD(&pst_blk->ob_map_head);
	pst_blk->vm_size = total_size;

	ret = alloc_pinned_mem_pages_node(pst_blk, total_size, node);
	if (ret) {
		/* Allocate host pinned memory without numa node when it's failed to
		 * allocate with numa node.
		 */
		ret = alloc_pinned_mem_pages(pst_blk, total_size);
	}

	if (ret) {
		cn_dev_err("alloc_pinned_mem_pages failed.");
		goto free_blk;
	}

	pst_blk->table = __create_sg_table_from_pinned(pst_blk);
	if (IS_ERR_OR_NULL(pst_blk->table)) {
		cn_dev_err("create sg_table failed.");
		free_pinned_mem_pages(pst_blk);
		goto free_blk;
	}

	return pst_blk;

free_blk:
	cn_kfree(pst_blk);
	pst_blk = NULL;
out:
	return pst_blk;
}

static struct pinned_mem *alloc_pinned_mem(CN_HOSTALLOC_TYPE type,
				 unsigned long va_start, unsigned long total_size)
{
	struct pinned_mem *pst_blk = NULL;
	int ret = 0;

	pst_blk = cn_kzalloc(sizeof(struct pinned_mem), GFP_KERNEL);
	if (!pst_blk) {
		cn_dev_err("Kmalloc pinned_mem failed.");
		goto out;
	}

	pst_blk->type = type;
	atomic_set(&pst_blk->ref_cnt, 0);
	atomic_set(&pst_blk->k_rcnt, 0);
	pst_blk->vm_size = total_size;
	INIT_LIST_HEAD(&pst_blk->ob_map_head);

	ret = alloc_pinned_mem_pages(pst_blk, total_size);
	if (ret) {
		cn_dev_err("alloc_pinned_mem_pages failed.");
		goto free_blk;
	}

	pst_blk->table = __create_sg_table_from_pinned(pst_blk);
	if (IS_ERR_OR_NULL(pst_blk->table)) {
		cn_dev_err("create sg_table failed.");
		free_pinned_mem_pages(pst_blk);
		goto free_blk;
	}

	return pst_blk;

free_blk:
	cn_kfree(pst_blk);
	pst_blk = NULL;
out:
	return pst_blk;
}

int __send_ob_data_to_device(int card_id, struct ob_data_rpc_t *ob_data)
{
	struct cn_mm_set *mm_set = NULL;
	struct cn_core_set *core;
	struct ret_msg remsg;
	size_t result_len;
	int ret;
	int send_len;

	/*send valid data.*/
	send_len = sizeof(struct ob_data_rpc_t) - sizeof(ob_data->data)
		+ ob_data->cnt * sizeof(struct ob_data_payload);

	mm_set = __get_mmset_with_index(card_id);
	if (!mm_set)
		return -ENODEV;

	core = (struct cn_core_set *)mm_set->core;

	memset(&remsg, 0, sizeof(remsg));
	ret = __mem_call_rpc(core, mm_set->endpoint, "rpc_cfg_outbound_win",
			ob_data, send_len,
			&remsg, &result_len,
			sizeof(struct ret_msg));
	if (ret || remsg.ret) {
		cn_dev_core_err(core, "cnrpc call failed.%#llx %#llx",
				(u64)ret, (u64)remsg.ret);
		ret = -EPIPE;
	}

	return ret;
}

static inline bool payload_not_full(int count)
{
	if (count % MAX_OB_PCI_ADDR_CNT != 0) {
		return true;
	}

	return false;
}

int camb_map_ob_win(struct ob_map_t *ob, int is_map_iova)
{
	struct sg_table *sg_table = ob->table;
	struct scatterlist *sg;
	int i, ret, err, cnt;
	unsigned long offset = 0;
	struct ob_data_rpc_t *ob_data = NULL;
	int index = 0, seg = 0;
	struct device *dev;
	int ob_data_size = RPC_TRANS_MAX_LEN(1);

	ob_data = (struct ob_data_rpc_t *)cn_kzalloc(ob_data_size, GFP_KERNEL);
	if (!ob_data) {
		cn_dev_err("ob_data_rpc_t alloc failed");
		return -ENOMEM;
	}

	cnt = sg_nents(sg_table->sgl);
	if (is_map_iova) {
		dev = cn_core_get_dev(ob->card_id);
		ret = dma_map_sg(dev, sg_table->sgl, cnt, DMA_BIDIRECTIONAL);
		if (ret != cnt) {
			ob->status = OB_MAP_ERROR;
			cn_kfree(ob_data);
			cn_dev_err("cfg outbound win failed.%#llx", (u64)ret);
			return -ENOMEM;
		}

		ob_data->tag = OB_DATA_MAP_SMMU_SOF;
	} else {
		ob_data->tag = OB_DATA_UNMAP_SMMU_SOF;
	}

	/* The arm will check whether the rpc trans is in the same context through
	 * the dpa, iova and size infomations. */
	ob_data->device_pa = ob->device_pa;
	ob_data->iova = ob->iova;
	ob_data->size = ob->iova_size;
	/* When mapping the ob wins, it will use the offset to get the device pa. */
	ob_data->offset = offset;
	/* the total nents count */
	ob_data->t_cnt = cnt;
	ob_data->s_cnt = 0;

	for_each_sg(sg_table->sgl, sg, cnt, i) {
		ob_data->data[index].pci_addr = sg_dma_address(sg);
		ob_data->data[index].size = sg_dma_len(sg);
		offset += sg_dma_len(sg);
		/* the ob_data count in the current rpc trans */
		index++;

		/**
		 * fill ob_data->data by cnt and MAX_OB_PCI_ADDR_CNT
		 * Max cnt is MAX_OB_PCI_ADDR_CNT that one rpc transfer..
		 **/
		if (payload_not_full(index) && !sg_is_last(sg)) {
			continue;
		}

		/* we have three scenes: 1. payload is full and 2.sg_is_last and
		 * 3.payload_is_full && sg_is_last. */
		if (sg_is_last(sg)) {
			if (is_map_iova) {
				ob_data->tag = OB_DATA_MAP_SMMU_EOF;
			} else {
				ob_data->tag = OB_DATA_UNMAP_SMMU_EOF;
			}
		} else if (seg) {
			/* to deal with the scene 1. */
			if (is_map_iova) {
				ob_data->tag = OB_DATA_MAP_SMMU_MOF;
			} else {
				ob_data->tag = OB_DATA_UNMAP_SMMU_MOF;
			}
		}

		ob_data->cnt = index;
		seg++;
		ret = __send_ob_data_to_device(ob->card_id, ob_data);
		if (ret) {
			err = ret;
			cn_dev_err("cfg ob win fail");
			goto send_error;
		}

		index = 0;
		/* reset the ob_data status for the next rpc trans */
		ob_data->tag = 0;
		ob_data->s_cnt += ob_data->cnt;
		ob_data->cnt = 0;
		/* update dpa info for the next ob_data frame */
		ob_data->offset = offset;
	}

	if (!is_map_iova) {
		dev = cn_core_get_dev(ob->card_id);
		dma_unmap_sg(dev, sg_table->sgl, cnt, DMA_BIDIRECTIONAL);
	}

	ob->status = OB_MAP_COMPLETE;
	cn_kfree(ob_data);
	return 0;

send_error:
	ob->status = OB_MAP_ERROR;
	cn_kfree(ob_data);
	return err;
}

int camb_release_ob_map(struct ob_map_t *ob_map)
{
	struct cn_mm_set *mm_set;
	int ret = 0;

	mm_set = __get_mmset_with_index(ob_map->card_id);
	if (!mm_set) {
		cn_dev_err("card id error failed.");
		return -EINVAL;
	}

	if (camb_map_ob_win(ob_map, 0)) {
		cn_dev_err("invalid cfg win error");
		ret = -EINVAL;
	}

	camb_dob_mem_free(ob_map->device_va, ob_map->device_pa,
			ob_map->iova_size, mm_set);

	cn_kfree(ob_map);

	return ret;
}

/* Direct call this function is dangerous
 * This function is internal use by mem and sbts only */
void cn_pinned_mem_free_pstblk(struct pinned_mem *pst_blk)
{
	struct ob_map_t *ob, *tmp;

	if (!pst_blk) {
		cn_dev_err("input handle is null");
		dump_stack();
		return;
	}

	if (pst_blk->kva_start) {
		udvm_ipc_handle_release((dev_ipc_handle_t)pst_blk->kva_start);
		vunmap((void *)(pst_blk->kva_start));
	}

	list_for_each_entry_safe(ob, tmp, &pst_blk->ob_map_head, list_node) {
		list_del(&ob->list_node);
		camb_release_ob_map(ob);
	}

	if (pst_blk->table) {
		sg_free_table(pst_blk->table);
		cn_kfree(pst_blk->table);
		pst_blk->table = NULL;
	}

	free_pinned_mem_pages(pst_blk);
	cn_kfree(pst_blk);
}

static void __free_pinned_mem(struct pinned_mem **ppst_blk)
/*acquire lock*/
{
	struct pinned_mem *pst_blk = NULL;

	if (!ppst_blk) {
		return;
	}

	pst_blk = *ppst_blk;
	if (!pst_blk) {
		return;
	}

	/*WARN_ON(atomic_read(&pst_blk->ref_cnt) != 0);*/

	delete_pinned_mem(&m_pinned_mem_root, pst_blk);

	write_unlock_my(&m_pinned_mem_root.rb_blk_lock);

	/* sbts return 1 if mm can release pst_blk */
	if (cn_sbts_idc_kaddr_rm(pst_blk))
		cn_pinned_mem_free_pstblk(pst_blk);

	*ppst_blk = NULL;

	write_lock_my(&m_pinned_mem_root.rb_blk_lock);
}

static void free_pinned_mem(struct pinned_mem **ppst_blk)
{
	struct pinned_mem *pst_blk = NULL;

	if (!ppst_blk) {
		return;
	}

	pst_blk = *ppst_blk;
	if (!pst_blk) {
		return;
	}

	write_lock_my(&m_pinned_mem_root.rb_blk_lock);
	if (atomic_read(&pst_blk->ref_cnt) == 0) {
		__free_pinned_mem(ppst_blk);
	}
	write_unlock_my(&m_pinned_mem_root.rb_blk_lock);
}

static unsigned long insert_uva_to_tree(struct vm_area_struct *vma, pid_t tgid,
		struct pinned_mem *pst_blk, unsigned long uaddr, unsigned long va_size,
		struct hostmem_priv_data *hostmem_priv)
{
	struct pinned_mem_va *pst_uva = NULL;
	struct pinned_mem_task *pst_task = NULL;
	unsigned long size = 0;
	unsigned long  usize = 0;
	int chunks = 0;
	int page_index = 0;
	int i = 0, insert_flag = 0;
	unsigned long va_start = uaddr;

	if (!pst_blk) {
		cn_dev_err("NULL ptr.");
		return 0;
	}

	if (va_size > pst_blk->vm_size) {
		cn_dev_err("NULL ptr.");
		return 0;
	}

	read_lock_my(&m_pinned_mem_root.rb_task_lock);

	pst_task = __FIND_TREE_NODE_BY_TASK(tgid);
	if (pst_task) {
		if (pst_task->hostmem_priv != hostmem_priv) {
			read_unlock_my(&m_pinned_mem_root.rb_task_lock);
			cn_dev_err("current pst_task(%d) not belongs to input priv(%px)",
				tgid, hostmem_priv);
			return 0;
		}

		pst_uva = __FIND_TREE_NODE_BY_UVA(pst_task, uaddr);
		if (pst_uva) {
			read_unlock_my(&m_pinned_mem_root.rb_task_lock);
			return 0;
		}
	}
	read_unlock_my(&m_pinned_mem_root.rb_task_lock);

	chunks = pst_blk->chunks;
	page_index = 0;

	for (i = 0; vma && i < chunks && usize < va_size; i++) {
		int ret = 0;

		size = pst_blk->pages_cnt[i] << PAGE_SHIFT;

		cn_mmap_write_lock(current->mm);
		ret = pinned_vm_insert_pages(vma, va_start, &pst_blk->pages[page_index],
									 pst_blk->pages_cnt[i]);
		cn_mmap_write_unlock(current->mm);
		if (ret) {
			cn_dev_err("remap_pfn_range failed.");
			return 0;
		}

		page_index += pst_blk->pages_cnt[i];
		va_start += size;
		usize += size;
	}

	pst_uva = cn_kzalloc(sizeof(struct pinned_mem_va), GFP_KERNEL);
	if (!pst_uva) {
		cn_dev_err("Kmalloc pinned_mem_va failed.");
		return 0;
	}

	pst_uva->task = (unsigned long)(tgid);
	pst_uva->va_start = uaddr;
	pst_uva->vm_size = va_size;
	pst_uva->pst_blk = pst_blk;
	atomic_set(&pst_uva->refcnt, 1);

	write_lock_my(&m_pinned_mem_root.rb_task_lock);
	pst_task = __FIND_TREE_NODE_BY_TASK(tgid);
	if (!pst_task) {
		pst_task = cn_kzalloc(sizeof(struct pinned_mem_task), GFP_ATOMIC);
		if (!pst_task) {
			cn_dev_err("Kmalloc pinned_mem_task failed.");
			write_unlock_my(&m_pinned_mem_root.rb_task_lock);
			cn_kfree(pst_uva);
			return 0;
		}

		pst_task->task = (unsigned long)(tgid);
		pst_task->size = 1;
		pst_task->rb_uva = RB_ROOT;
		pst_task->hostmem_priv = hostmem_priv;
		atomic_set(&pst_task->uva_cnt, 0);
		atomic_set(&pst_task->refcnt, 1);

		insert_pinned_mem_task(&m_pinned_mem_root, pst_task);
		insert_flag = 1;
	} else {
		WARN(pst_task->hostmem_priv != hostmem_priv,
			 "ATTENTION: alloc pinned memory with multi different fp, it's not allowed");
	}

	atomic_inc(&pst_task->uva_cnt);
	insert_pinned_mem_va(pst_task, pst_uva);
	write_unlock_my(&m_pinned_mem_root.rb_task_lock);

	if (insert_flag) {
		spin_lock(&hostmem_priv->task_lock);
		list_add(&pst_task->lnode, &hostmem_priv->task_list);
		spin_unlock(&hostmem_priv->task_lock);
	}

	return va_size;
}

static unsigned long
__remove_uva_from_tree(pid_t tgid, unsigned long va, bool is_equal)
{
	struct pinned_mem_va *pst_uva = NULL;
	struct pinned_mem_task *pst_task = NULL;
	struct pinned_mem *pst_blk = NULL;
	unsigned long size = 0;
	int need_free = 0;

	write_lock_my(&m_pinned_mem_root.rb_task_lock);
	pst_task = __FIND_TREE_NODE_BY_TASK(tgid);
	if (!pst_task) {
		write_unlock_my(&m_pinned_mem_root.rb_task_lock);
		goto out;
	}

	if (is_equal) {
		pst_uva = __FIND_TREE_NODE_BY_UVA_EQ(pst_task, va);
	} else {
		pst_uva = __FIND_TREE_NODE_BY_UVA(pst_task, va);
	}

	if (!pst_uva) {
		write_unlock_my(&m_pinned_mem_root.rb_task_lock);
		goto out;
	}

	pst_blk = pst_uva->pst_blk;
	if (!pst_blk) {
		write_unlock_my(&m_pinned_mem_root.rb_task_lock);
		goto out;
	}

	if (!atomic_sub_and_test(1, &pst_uva->refcnt)) {
		write_unlock_my(&m_pinned_mem_root.rb_task_lock);
		goto out;
	}

	size = pst_uva->vm_size;
	delete_pinned_mem_va(pst_task, pst_uva);
	cn_kfree(pst_uva);

	atomic_dec(&pst_task->uva_cnt);

	/* check pinned mem tree */
	if (atomic_sub_and_test(1, &pst_blk->ref_cnt))
		need_free = 1;

	write_unlock_my(&m_pinned_mem_root.rb_task_lock);

	if (need_free) {
		free_pinned_mem(&pst_blk);
	}

out:
	return size;
}

static unsigned long remove_uva_from_tree(pid_t tgid, unsigned long va)
{
	return __remove_uva_from_tree(tgid, va, true);
}

int pinned_mem_open(void **hostmem_priv)
{
	struct hostmem_priv_data *priv = NULL;

	priv = cn_kzalloc(sizeof(struct hostmem_priv_data), GFP_KERNEL);
	if (!priv) {
		cn_dev_err("alloc memory for privdata failed!");
		return -ENOMEM;
	}

	INIT_LIST_HEAD(&priv->task_list);
	spin_lock_init(&priv->task_lock);

	*hostmem_priv = (void *)priv;
	return 0;
}

/*
 * free pinned mem when process close all fds
 */
int pinned_mem_close(void *hostmem_priv)
{
	int reg_cnt = 0, release_task = 0;
	struct pinned_mem_va  *pst_uva = NULL;
	struct pinned_mem_task *tmp = NULL, *pos = NULL;
	struct pinned_mem     *pst_blk = NULL;
	struct hostmem_priv_data *priv = (struct hostmem_priv_data *)hostmem_priv;
	struct list_head free_list;

	if (!priv)
		return -EINVAL;

	INIT_LIST_HEAD(&free_list);

	spin_lock(&priv->task_lock);
	list_for_each_entry_safe(pos, tmp, &priv->task_list, lnode)
		list_move(&pos->lnode, &free_list);
	spin_unlock(&priv->task_lock);

	list_for_each_entry_safe(pos, tmp, &free_list, lnode) {
		list_del_init(&pos->lnode);

		write_lock_my(&m_pinned_mem_root.rb_task_lock);
		if (atomic_sub_and_test(1, &pos->refcnt)) {
			delete_pinned_mem_task(&m_pinned_mem_root, pos);
			release_task = 1;
		}
		write_unlock_my(&m_pinned_mem_root.rb_task_lock);

		if (!release_task)
			continue;

		tree_traverse_and_operate(pos->rb_uva, pinned_mem_va, {
			pst_uva = post;
			pst_blk = pst_uva->pst_blk;
			reg_cnt = atomic_sub_and_test(1, &pst_blk->ref_cnt);
			if (reg_cnt) {
				free_pinned_mem(&pst_blk);
			}

			delete_pinned_mem_va(pos, pst_uva);
			cn_kfree(pst_uva);
			ret = 1;
		});

		release_task = 0;
		cn_kfree(pos);
	}

	cn_kfree(priv);
	return 0;
}

unsigned long pinned_mem_info(struct seq_file *m)
{
	unsigned long size = 0;
	unsigned long all_size = 0;
	struct pinned_mem_task *pst_tmp = NULL;

	if (!m)
		return 0;

	read_lock_my(&m_pinned_mem_root.rb_task_lock);
	tree_traverse_and_operate(m_pinned_mem_root.rb_task, pinned_mem_task, {
		pst_tmp = post;
		seq_printf(m, "TGID %ld:\n", post->task);
		size = 0;
		tree_traverse_and_operate(pst_tmp->rb_uva, pinned_mem_va, {
			size += post->vm_size;
			all_size += post->vm_size;
			seq_printf(m, "  |->UVA: 0x%lx-0x%lx   KVA: 0x%lx   REF: %d\n",
				post->va_start, post->va_start + post->vm_size,
				post->pst_blk->kva_start,
				atomic_read(&(post->pst_blk->ref_cnt)));
		});
		seq_printf(m, "  |->MemTotal 0x%lx\n", size);
	});
	read_unlock_my(&m_pinned_mem_root.rb_task_lock);

	seq_printf(m, "MemTotal 0x%lx\n", all_size);
	return 0;
}

int cn_pinned_mem_init(void)
{
	m_pinned_mem_root.rb_blk = RB_ROOT;
	m_pinned_mem_root.rb_task = RB_ROOT;
#if USE_SPINLOCK
	rwlock_init(&m_pinned_mem_root.rb_blk_lock);
	rwlock_init(&m_pinned_mem_root.rb_task_lock);
#else
	init_rwsem(&m_pinned_mem_root.rb_blk_lock);
	init_rwsem(&m_pinned_mem_root.rb_task_lock);
#endif
	return 0;
}

void cn_pinned_mem_deinit(void)
{
	struct pinned_mem_task *pst_tmp = NULL;

	write_lock_my(&m_pinned_mem_root.rb_task_lock);
	tree_traverse_and_operate(m_pinned_mem_root.rb_task, pinned_mem_task, {
		pst_tmp = post;
		tree_traverse_and_operate(pst_tmp->rb_uva, pinned_mem_va, {
			delete_pinned_mem_va(pst_tmp, post);
			cn_kfree(post);
			ret = 1;
		});

		delete_pinned_mem_task(&m_pinned_mem_root, pst_tmp);
		cn_kfree(pst_tmp);
		ret = 1;
	});
	write_unlock_my(&m_pinned_mem_root.rb_task_lock);

	write_lock_my(&m_pinned_mem_root.rb_blk_lock);
	tree_traverse_and_operate(m_pinned_mem_root.rb_blk, pinned_mem, {
		__free_pinned_mem(&post);
		ret = 1;
	});
	write_unlock_my(&m_pinned_mem_root.rb_blk_lock);

	return;
}

struct page *cn_pinned_mem_get_pages(struct pinned_mem *pst_blk, unsigned long uva_start,
	unsigned long cur_va, unsigned long *pcount)
{
	int chunks = 0;
	int pg_index = 0;
	int i = 0;
	int pg_offset = 0;
	int pg_cnt = 0;
	struct page *ppage = NULL;

	if (!pst_blk || !pcount) {
		return NULL;
	}

	if (uva_start > cur_va) {
		cn_dev_err("can not find uva start(0x%lx) cur_va(0x%lx).", uva_start, cur_va);
		return NULL;
	}

	*pcount = 0;

	chunks = pst_blk->chunks;

	pg_offset = (cur_va - uva_start) >> PAGE_SHIFT;

	for (i = 0; i < chunks; i++) {
		pg_cnt = pst_blk->pages_cnt[i];
		if (pg_offset < pg_cnt) {
			*pcount = pg_cnt - pg_offset;
			ppage = pst_blk->pages[pg_index + pg_offset];
			break;
		}

		pg_offset -= pg_cnt;
		pg_index += pg_cnt;
	}

	return ppage;
}

int cn_pinned_mem_get_chunks(struct pinned_mem *pst_blk, unsigned long uva_start,
	unsigned long cur_va, size_t len)
{
	unsigned long cur_va_end = cur_va + len;
	int pg_offset;
	int pg_cnt;
	int start_chunk;
	int end_chunk;

	if (!pst_blk) {
		cn_dev_err("psk blk is null");
		return -1;
	}

	if (uva_start > cur_va) {
		cn_dev_err("can not find uva start(0x%lx) cur_va(0x%lx).", uva_start, cur_va);
		return -1;
	}

	pg_cnt = 0;
	pg_offset = (cur_va - uva_start) >> PAGE_SHIFT;
	for (start_chunk = 0; start_chunk < pst_blk->chunks; start_chunk++) {
		pg_cnt += pst_blk->pages_cnt[start_chunk];
		if (pg_cnt >= pg_offset)
			break;
	}

	pg_cnt = 0;
	pg_offset = (cur_va_end - uva_start) >> PAGE_SHIFT;
	if ((cur_va_end - uva_start) % PAGE_SIZE)
		pg_offset++;
	for (end_chunk = 0; end_chunk < pst_blk->chunks; end_chunk++) {
		pg_cnt += pst_blk->pages_cnt[end_chunk];
		if (pg_cnt >= pg_offset)
			break;
	}

	if (start_chunk > end_chunk) {
		cn_dev_err("get chunk error start_chunk:%d end_chunk:%d", start_chunk, end_chunk);
		return -1;
	}

	return end_chunk - start_chunk + 1;
}

/*
 * check va in which hash entry
 *
 * cn_pinned_mem_check must running in userspace process context.
 * heap mem space maybe not PAGE_ALIGN which align with 0x10, So add size to check.
 */
struct pinned_mem_va *cn_pinned_mem_check(struct task_struct *task,
		unsigned long va, unsigned long size)
{
	struct pinned_mem_va *pst_uva = NULL;
	pid_t tgid = task->tgid;

	pst_uva = find_pinned_mem_va(tgid, va, false);
	if (pst_uva && (va + size) > (pst_uva->va_start + pst_uva->vm_size)) {
		return NULL;
	}

	return pst_uva;
}

int cn_pinned_mem_uva_locked(unsigned long va)
{
	struct pinned_mem_va *pst_uva = NULL;
	int ret = -EINVAL;

	write_lock_my(&m_pinned_mem_root.rb_task_lock);
	pst_uva = __find_pinned_mem_va(current->tgid, va, false);

	if (pst_uva) {
		atomic_inc(&pst_uva->refcnt);
		ret = 0;
	}

	write_unlock_my(&m_pinned_mem_root.rb_task_lock);
	return ret;
}

void cn_pinned_mem_uva_unlocked(unsigned long va)
{
	unsigned long size = 0;

	size = __remove_uva_from_tree(current->tgid, va, false);
	if (size > 0) { /* size > 0 means remove success */
		vm_munmap(va, size);
	}
}

/*
 * check kva in which hash entry
 */
struct pinned_mem *
cn_async_pinned_mem_check(unsigned long kva)
{
	struct pinned_mem  *pst_kva = NULL;

	read_lock_my(&m_pinned_mem_root.rb_blk_lock);
	pst_kva = __FIND_TREE_NODE_BY_KVA(kva);
	read_unlock_my(&m_pinned_mem_root.rb_blk_lock);

	return pst_kva;
}

/*
 * Alloc the host pinned memory with numa node.
 * And same as the cn_pinned_mem_alloc function, it only be used in current task
 * context.
 */
int cn_pinned_mem_alloc_node(struct file *fp, unsigned long arg, unsigned int cond)
{
	struct pinned_mem_node_param *pm_param = NULL;
	struct vm_area_struct *vma;
	struct pinned_mem *pst_blk = NULL;
	int ret;
	unsigned long va = 0;
	unsigned long size;
	unsigned long valid_size = 0;
	unsigned int id = -1; /* core id */
	unsigned int node = -1; /* memory numa node */
	CN_HOSTALLOC_TYPE type = CN_HOSTALLOC_TYPE_DEFAULT;
	struct cn_mm_set *mm_set = NULL;

	pm_param = (struct pinned_mem_node_param *)cn_kzalloc(cond, GFP_KERNEL);
	if (!pm_param) {
		cn_dev_err("pm_param alloc failed.");
		return -ENOMEM;
	}

	ret = copy_from_user((void *)pm_param, (void *)arg, cond);
	if (ret) {
		cn_dev_err("copy_from_user failed.");
		ret = -EINVAL;
		goto free_pm_param;
	}

	size = pm_param->size;
	if ((long)size <= 0) {
		cn_dev_err("pinned mem size : %ld invalid", (long)size);
		ret = -EINVAL;
		goto free_pm_param;
	}

	if (!check_si_meminfo(size)) {
		cn_dev_err("The host memory free size is less than allocated size!");
		ret = -ENOMEM;
		goto free_pm_param;
	}

	va = vm_mmap(fp, 0, size, PROT_READ | PROT_WRITE, MAP_SHARED, 0);
	if (IS_ERR_VALUE(va) || (va + size < va)) {
		cn_dev_err("vm_mmap error va:%lx, size:%ld", va, size);
		ret = -ENOMEM;
		goto free_pm_param;
	}

	vma = pinned_mem_find_vma(current->mm, va, size);
	if (!vma) {
		cn_dev_err("mem alloc find vma is NULL");
		ret = -ENOMEM;
		goto free_vm_mmap;
	}

	id = pm_param->id;
	if ((int)id < 0) {
		pst_blk = alloc_pinned_mem(type, va, size);
		goto pst_chk;
	}

	mm_set = __get_mmset_with_index(id);
	if (mm_set->numa_enable == true) {
		/* Get host memory numa node with device id */
		node = cn_core_get_numa_node(id);
		if (unlikely((int)node < 0)) {
			pst_blk = alloc_pinned_mem(type, va, size);
		} else {
			pst_blk = alloc_pinned_mem_node(type, va, size, node);
		}
	} else {
		pst_blk = alloc_pinned_mem(type, va, size);
	}

pst_chk:
	if (!pst_blk) {
		cn_dev_err("alloc pinned mem failed. size(0x%lx)", size);
		ret = -ENOMEM;
		goto free_vm_mmap;
	}

	atomic_inc(&pst_blk->ref_cnt);
	/*default value is CN_MEMHOSTALLOC_DEVICEMAP*/
	pst_blk->flags = CN_MEMHOSTALLOC_DEVICEMAP;

	/* map to kernel space */
	ret = pinnde_mem_vmap(pst_blk);
	if (ret) {
		atomic_dec(&pst_blk->ref_cnt);
		goto free_pinned_mems;
	}

	valid_size = insert_uva_to_tree(vma, current->tgid, pst_blk, va, size,
							get_hostmem_priv(fp));
	if (valid_size != size) {
		cn_dev_err("insert_uva_to_tree size not match. %#llx %#llx\n",
				(u64)valid_size, (u64)size);
		ret = -ENOMEM;
		atomic_dec(&pst_blk->ref_cnt);
		goto free_pinned_mems;
	}

	pm_param->uaddr = (unsigned long)va;
	if (copy_to_user((void *)arg, (void *)pm_param, cond)) {
		cn_dev_err("copy_to_user failed.");
		ret = -EINVAL;
		goto free_remove;
	}

	cn_kfree(pm_param);
	return 0;

free_remove:
	if (!remove_uva_from_tree(current->tgid, va)) {
		cn_dev_err("remove_uva_from_tree error.");
	}
	pst_blk = NULL;
free_pinned_mems:
	free_pinned_mem(&pst_blk);
free_vm_mmap:
	vm_munmap(va, size);
free_pm_param:
	cn_kfree(pm_param);
	return ret;
}

static int cn_pinned_mem_alloc_internal(struct file *fp, unsigned long *p_va, unsigned long size, int flags)
{
	struct vm_area_struct *vma;
	struct pinned_mem *pst_blk = NULL;
	int ret;
	unsigned long va = 0;
	unsigned long valid_size = 0;
	CN_HOSTALLOC_TYPE type = CN_HOSTALLOC_TYPE_DEFAULT;

	if (!check_si_meminfo(size)) {
		cn_dev_err("remain host memory is not support use!");
		return -ENOMEM;
	}

	va = vm_mmap(fp, 0, size, PROT_READ | PROT_WRITE, MAP_SHARED, 0);
	if (IS_ERR_VALUE(va) || (va + size < va)) {
		cn_dev_err("vm_mmap error va:%lx, size:%ld", va, size);
		return -ENOMEM;
	}

	vma = pinned_mem_find_vma(current->mm, va, size);
	if (!vma) {
		cn_dev_err("mem alloc find vma is NULL");
		ret = -ENOMEM;
		goto free_vm_mmap;
	}

	pst_blk = alloc_pinned_mem(type, va, size);
	if (!pst_blk) {
		cn_dev_err("alloc pinned mem failed. size(0x%lx)", size);
		ret = -ENOMEM;
		goto free_vm_mmap;
	}
	atomic_inc(&pst_blk->ref_cnt);
	pst_blk->flags = flags;

	/* map to kernel space */
	ret = pinnde_mem_vmap(pst_blk);
	if (ret) {
		atomic_dec(&pst_blk->ref_cnt);
		goto free_pinned_mems;
	}

	valid_size = insert_uva_to_tree(vma, current->tgid, pst_blk, va, size,
							get_hostmem_priv(fp));
	if (valid_size != size) {
		cn_dev_err("insert_uva_to_tree size not match.\n");
		ret = -ENOMEM;
		atomic_dec(&pst_blk->ref_cnt);
		goto free_pinned_mems;
	}

	*p_va = va;

	return 0;

free_pinned_mems:
	free_pinned_mem(&pst_blk);
free_vm_mmap:
	vm_munmap(va, size);
	return ret;
}

static int cn_pinned_mem_free_internal(unsigned long va, unsigned long size)
{
	int ret;

	if (!remove_uva_from_tree(current->tgid, va)) {
		cn_dev_err("remove_uva_from_tree error: %ld.", va);
		return -EFAULT;
	}

	ret = vm_munmap(va, size);
	if (ret) {
		cn_dev_err("vm_munmap error va %lx size %lx ret: %d",
				va, size, ret);
		return ret;
	}

	return 0;
}

/*
 * Alloc the host pinned memory with numa node and type.
 * And same as the cn_pinned_mem_alloc function, it only be used in current task
 * context.
 */
int cn_pinned_mem_flag_alloc(struct file *fp, unsigned long arg, unsigned int cond)
{
	struct pinned_mem_flag_param pm_flag_param;
	int ret;
	unsigned long size;
	unsigned long uva;
	struct cn_mm_set *mm_set = NULL;

	ret = copy_from_user((void *)&pm_flag_param, (void *)arg, cond);
	if (ret) {
		cn_dev_err("copy_from_user failed.");
		return -EINVAL;
	}

	mm_set = __get_mmset_with_index(pm_flag_param.card_id);
	if (!mm_set) {
		cn_dev_err("card id error.");
		return -EINVAL;
	}

	if (!mm_set->obmap_support) {
		cn_dev_err("No support outbound.");
		return -EPERM;
	}

	if (pm_flag_param.flags != CN_MEMHOSTALLOC_DEVICEMAP) {
		cn_dev_err("only support CN_MEMHOSTALLOC_DEVICEMAP current");
		return -EINVAL;
	}

	size = camb_dob_size_align(pm_flag_param.size, mm_set);
	if (!size) {
		cn_dev_err("size align fail");
		return -EINVAL;
	}

	ret = cn_pinned_mem_alloc_internal(fp, &uva, size, pm_flag_param.flags);
	if (ret) {
		cn_dev_err("pinned mem alloc internal fail.");
		return ret;
	}
	pm_flag_param.uaddr = uva;

	if (copy_to_user((void *)arg, (void *)&pm_flag_param, cond)) {
		cn_dev_err("copy_to_user failed.");
		cn_pinned_mem_free_internal(pm_flag_param.uaddr, size);
		return -EINVAL;
	}

	return 0;
}

bool __wait_ob_map_complete(struct ob_map_t *ob_map)
{
	int time_out = 10000;

	while (time_out--) {
		if (ob_map->status == OB_MAP_COMPLETE)
			return true;

		udelay(100);
	}

	cn_dev_err("status:%d error", ob_map->status);

	return false;
}

/*return 0 if mapped && mapped successful, other value mapped error or not mapped*/
int camb_search_ob_map(struct list_head *head, int card_id, struct ob_map_t **obmap)
{
	struct ob_map_t *ob, *tmp;
	int find_flag = 0;

	list_for_each_entry_safe(ob, tmp, head, list_node) {
		if (card_id == ob->card_id) {
			*obmap = ob;
			find_flag = 1;
			break;
		}
	}

	/*not found ob map*/
	if (!find_flag)
		return -ENXIO;

	/**
	 * ob_map has been found here,but maybe not use,
	 * because other thread maybe mapping iova.
	 * We must use spin_lock, but map iova might_sleep,
	 * so map iova after spin_unlock. Here check whether
	 * map successful.
	 **/
	if (__wait_ob_map_complete(ob)) {
		return 0;
	}

	return -EINVAL;
}

int __register_uva_to_pinned_mem(struct file *fp, unsigned long va, unsigned long size, int flags)
{
	struct pinned_mem *pst_blk = NULL;
	int ret = 0, pages_needed, cnt;
	struct mm_struct *mm = current->mm;
	u64 valid_size;
	u64 va_start;
	struct page **tmp_pages;
	int *tmp_index;
	int i;
	int chunks;
	pid_t tgid = current->tgid;
	struct vm_area_struct *vma;

	cn_mmap_write_lock(mm);

	/*Maybe vma is stack space.*/
	vma = find_vma(mm, va);
	if (!vma || va < vma->vm_start || (va + size) > vma->vm_end) {
		cn_dev_err("uva:%#lx size:%#lx is invalid", va, size);
		if (vma) {
			cn_dev_err("vma :va:%#llx size:%#llx", (u64)vma->vm_start,
					(u64)vma->vm_end - (u64)vma->vm_start);
		}
		cn_mmap_write_unlock(mm);
		return -EINVAL;
	}

	cn_mmap_write_unlock(mm);

	/*va and size have been PAGE_ALIGNED.*/
	pages_needed = size / PAGE_SIZE;
	va_start = va;

	tmp_pages = cn_vmalloc(sizeof(struct page *) * pages_needed);
	if (!tmp_pages) {
		cn_dev_err("vmalloc fail.");
		return -ENOMEM;
	}
	memset(tmp_pages, 0, sizeof(struct pages *) * pages_needed);

	tmp_index = cn_vmalloc(sizeof(int) * pages_needed);
	if (!tmp_index) {
		cn_dev_err("no os mem");
		ret = -ENOMEM;
		goto free_pages;
	}
	memset(tmp_index, 0, sizeof(int) * pages_needed);

	cn_mmap_write_lock(mm);
	cnt = cn_get_user_pages(va_start, pages_needed, FOLL_WRITE, tmp_pages, NULL);
	cn_mmap_write_unlock(mm);

	if (cnt != pages_needed) {
		cn_dev_err("get user pages fail cnt:%d,%d", cnt, pages_needed);
		ret = -ENXIO;
		goto put_pages;
	}

	chunks = 1;
	for (i = 1; i < cnt; ++i) {
		tmp_index[chunks - 1]++;
		if (page_to_pfn(tmp_pages[i]) != page_to_pfn(tmp_pages[i - 1]) + 1) {
			chunks++;
		}
	}
	tmp_index[chunks - 1]++;

	pst_blk = cn_kzalloc(sizeof(struct pinned_mem), GFP_KERNEL);
	if (!pst_blk) {
		ret = -ENOMEM;
		cn_dev_err("Kmalloc pinned_mem failed.");
		goto put_pages;
	}

	pst_blk->pages_cnt = tmp_index;
	pst_blk->pages = tmp_pages;
	pst_blk->chunks = chunks;
	pst_blk->flags = flags;

	pst_blk->type = CN_HOSTALLOC_TYPE_REGISTER;
	atomic_set(&pst_blk->ref_cnt, 0);
	atomic_set(&pst_blk->k_rcnt, 0);
	pst_blk->vm_size = size;
	INIT_LIST_HEAD(&pst_blk->ob_map_head);

	atomic_inc(&pst_blk->ref_cnt);

	valid_size = insert_uva_to_tree(NULL, tgid, pst_blk, va_start, size, get_hostmem_priv(fp));
	if (valid_size != size) {
		cn_dev_err("insert_uva_to_tree size not match.\n");
		ret = -ENOMEM;
		goto free_blk;
	}

	return 0;

free_blk:
	cn_kfree(pst_blk);
put_pages:
	for (i = 0; i < cnt; i++) {
		put_page(tmp_pages[i]);
	}
	cn_vfree(tmp_index);
free_pages:
	cn_vfree(tmp_pages);
	return ret;
}

struct pinned_mem_va *__search_pst_uva(u64 va, u64 size)
{
	struct pinned_mem_task *pst_task = NULL;
	struct pinned_mem_va *pst_uva = NULL;

	pst_task = __FIND_TREE_NODE_BY_TASK(current->tgid);
	if (!pst_task) {
		return NULL;
	}

	pst_uva = __FIND_TREE_NODE_BY_UVA(pst_task, va);
	if (!pst_uva) {
		return NULL;
	}

	if ((pst_uva->va_start + pst_uva->vm_size) < (va + size)) {
		return NULL;
	}

	return pst_uva;
}

/*this function need hold m_pinned_mem_root.rb_task_lock*/
static int register_uva_to_pinned_mem(struct file *fp, u64 uva, u64 size, int card_id, int flags)
{
	struct pinned_mem_va *pst_uva = NULL;
	int ret;

	write_lock_my(&m_pinned_mem_root.rb_task_lock);

	pst_uva = __search_pst_uva(uva, size);
	if (pst_uva) {
		if (pst_uva->pst_blk->type == CN_HOSTALLOC_TYPE_REGISTER) {
			/*TODO: need return already value*/
			cn_dev_err("%#llx already register.", uva);
		} else {
			cn_dev_err("This type no support register.");
		}

		write_unlock_my(&m_pinned_mem_root.rb_task_lock);
		return -EINVAL;
	}

	write_unlock_my(&m_pinned_mem_root.rb_task_lock);

	/*uva is stack or heap space, here maybe sleep.*/
	ret = __register_uva_to_pinned_mem(fp, uva, size, flags);
	if (ret) {
		cn_dev_err("register uva to pinned mem error");
	}

	return ret;
}

struct ob_map_t *
camb_init_ob_map(struct sg_table *table, unsigned long size, int card_id,
		dev_addr_t iova)
{
	unsigned long aligned_size = ALIGN(size, camb_get_page_size());
	struct cn_mm_set *mm_set = NULL;
	struct ob_map_t *ob = NULL;
	phys_addr_t dev_paddr = 0;
	dev_addr_t dev_vaddr = 0;
	int ret = 0;

	mm_set = __get_mmset_with_index(card_id);
	if (!mm_set) {
		cn_dev_err("card id error failed.");
		return NULL;
	}

	ob = cn_kzalloc(sizeof(struct ob_map_t), GFP_ATOMIC);
	if (!ob) {
		cn_dev_err("os mem alloc fail.");
		return NULL;
	}

	ob->card_id = card_id;
	ob->status = OB_RPC_CONFIG;
	ob->table = table;

	ret = camb_dob_mem_alloc(&dev_paddr, &dev_vaddr, aligned_size, ob->table, mm_set);
	if (ret) {
		cn_dev_err("dob mem alloc fail.");
		cn_kfree(ob);
		return NULL;
	}

	ob->device_pa = dev_paddr;
	ob->device_va = dev_vaddr;
	ob->iova = !iova ? dev_vaddr : iova;
	ob->iova_size = aligned_size;
	INIT_LIST_HEAD(&ob->list_node);

	return ob;
}

int cn_pinned_mem_host_register(struct file *fp, unsigned long arg,
		unsigned int cond)
{
	struct pinned_mem_host_reg_param pm_param = {0};
	int ret;
	CN_MEMHOSTREGISTER_FLAG flag;
	struct cn_mm_set *mm_set = NULL;

	if (cond != sizeof(pm_param)) {
		cn_dev_err("param error.");
		return -EINVAL;
	}

	ret = copy_from_user((void *)&pm_param, (void *)arg, cond);
	if (ret) {
		cn_dev_err("copy_from_user failed.");
		return -EINVAL;
	}

	mm_set = __get_mmset_with_index(pm_param.card_id);
	if (!mm_set) {
		cn_dev_err("card id error.");
		return -EINVAL;
	}

	if (!mm_set->obmap_support) {
		cn_dev_err("No support outbound.");
		return -EPERM;
	}

	if (!PAGE_ALIGNED(pm_param.size) || !PAGE_ALIGNED(pm_param.uaddr)) {
		cn_dev_err("%#llx %#llx is error, need PAGE_ALIGNED.",
				pm_param.size, pm_param.uaddr);
		return -EINVAL;
	}

	flag = pm_param.flags;
	if (flag != CN_MEMHOSTREGISTER_DEVICEMAP) {
		cn_dev_err("only support CN_MEMHOSTREGISTER_DEVICEMAP current");
		return -EINVAL;
	}

	flag = CN_MEMHOSTALLOC_DEVICEMAP;

	if (addr_is_udvm(pm_param.uaddr)) {
		ret = camb_peer_register((u64)fp, pm_param.uaddr, pm_param.size,
					pm_param.card_id, flag, NULL);
	} else {
		ret = register_uva_to_pinned_mem(fp, pm_param.uaddr, pm_param.size,
					pm_param.card_id, flag);
	}

	if (ret) {
		cn_dev_err("register fail.");
	}

	return ret;
}

struct pinned_mem_va* __search_register_pst_uva(u64 uva)
{
	struct pinned_mem_va *pst_uva = NULL;
	struct pinned_mem *pst_blk = NULL;

	pst_uva = __search_pst_uva(uva, 0);
	if (!pst_uva) {
		return NULL;
	}

	if (uva != pst_uva->va_start) {
		cn_dev_err("uva is error. %#llx need:%#llx", uva,
				(u64)pst_uva->va_start);
		return NULL;
	}

	pst_blk = pst_uva->pst_blk;
	if (!pst_blk) {
		cn_dev_err("pst_blk is NULL\n");
		return NULL;
	}

	if (pst_blk->type != CN_HOSTALLOC_TYPE_REGISTER) {
		cn_dev_err("pst_blk or type(%d) is invalid\n", pst_blk->type);
		return NULL;
	}

	return pst_uva;
}

int cn_pinned_mem_host_unregister(struct file *fp, unsigned long arg,
		unsigned int cond)
{
	struct pinned_mem_host_unreg_param pm_param = {0};
	struct pinned_mem_va *pst_uva = NULL;
	u64 va;
	struct ob_map_t *ob_map = NULL;
	int ret;
	struct cn_mm_set *mm_set = NULL;

	if (cond != sizeof(pm_param)) {
		cn_dev_err("pinned mem param error.");
		return -EINVAL;
	}

	ret = copy_from_user((void *)&pm_param, (void *)arg, cond);
	if (ret) {
		cn_dev_err("copy_from_user failed.");
		return -EINVAL;
	}

	mm_set = __get_mmset_with_index(pm_param.card_id);
	if (!mm_set) {
		cn_dev_err("card id error.");
		return -EINVAL;
	}

	if (!mm_set->obmap_support) {
		cn_dev_err("No support outbound.");
		return -EPERM;
	}

	if (addr_is_udvm(pm_param.uaddr)) {
		return camb_peer_unregister((u64)fp, pm_param.uaddr, pm_param.card_id, NULL);
	}

	write_lock_my(&m_pinned_mem_root.rb_task_lock);
	pst_uva = __search_register_pst_uva(pm_param.uaddr);
	if (!pst_uva) {
		cn_dev_err("Not find pst_uva that type is register.");
		write_unlock_my(&m_pinned_mem_root.rb_task_lock);
		return -EINVAL;
	}

	/**
	 * 1.find ob_map, but status is error,return error.
	 * 2.find ob_map,status is normal.continue.
	 * 3.Not find ob_map.status is error.continue,reason:
	 * double unregister or not invoke get_device_pointer function.
	 **/
	ret = camb_search_ob_map(&pst_uva->pst_blk->ob_map_head, pm_param.card_id, &ob_map);
	if (ob_map && ret) {
		/*find ob_map, but status not complete.*/
		cn_dev_err("uva is busy %d", ret);
		write_unlock_my(&m_pinned_mem_root.rb_task_lock);
		return -EINVAL;
	}
	ret = 0;

	va = pst_uva->va_start;

	if (ob_map)
		list_del(&ob_map->list_node);

	write_unlock_my(&m_pinned_mem_root.rb_task_lock);

	if (ob_map) {
		ret = camb_release_ob_map(ob_map);
	}

	if (!remove_uva_from_tree(current->tgid, va)) {
		cn_dev_err("remove_uva_from_tree error.");
		return -EFAULT;
	}

	return ret;
}

int cn_pinned_mem_get_flags(struct file *fp, unsigned long arg,
		unsigned int cond)
{
	struct pinned_mem_get_flags_param pm_param = {0};
	struct pinned_mem_va *pst_uva = NULL;
	struct pinned_mem *pst_blk = NULL;
	struct cn_mm_set *mm_set = NULL;

	if (cond != sizeof(pm_param)) {
		cn_dev_err("pinned mem param error.");
		return -EINVAL;
	}

	if (copy_from_user((void *)&pm_param, (void *)arg, cond)) {
		cn_dev_err("copy_from_user failed.");
		return -EINVAL;
	}

	mm_set = __get_mmset_with_index(pm_param.card_id);
	if (!mm_set) {
		cn_dev_err("card id error.");
		return -EINVAL;
	}

	if (!mm_set->obmap_support) {
		cn_dev_err("No support outbound.");
		return -EPERM;
	}

	write_lock_my(&m_pinned_mem_root.rb_task_lock);
	pst_uva = __search_pst_uva(pm_param.uaddr, 0);
	if (!pst_uva) {
		cn_dev_err("uva:%#llx is invalid\n", pm_param.uaddr);
		return -EINVAL;
	}

	pst_blk = pst_uva->pst_blk;
	if (!pst_blk) {
		cn_dev_err("pst_blk is invalid\n");
		return -EINVAL;
	}

	pm_param.flags = pst_blk->flags;
	write_unlock_my(&m_pinned_mem_root.rb_task_lock);

	if (copy_to_user((void *)arg, (void *)&pm_param, cond)) {
		cn_dev_err("copy_to_user failed.");
		return -EINVAL;
	}

	return 0;
}

int cn_pinned_mem_get_device_pointer(struct file *fp, unsigned long arg,
		unsigned int cond)
{
	struct pinned_mem_get_device_pointer_param pm_param = {0};
	struct pinned_mem *pst_blk = NULL;
	struct pinned_mem_va *pst_uva = NULL;
	unsigned long size = 0;
	int card_id;
	int ret;
	struct ob_map_t *ob_map = NULL;
	struct cn_mm_set *mm_set = NULL;

	if (cond != sizeof(pm_param)) {
		cn_dev_err("param error.");
		return -EINVAL;
	}

	ret = copy_from_user((void *)&pm_param, (void *)arg, cond);
	if (ret) {
		cn_dev_err("copy_from_user failed.");
		return -EINVAL;
	}

	mm_set = __get_mmset_with_index(pm_param.card_id);
	if (!mm_set) {
		cn_dev_err("card id error.");
		return -EINVAL;
	}

	if (!mm_set->obmap_support) {
		cn_dev_err("No support outbound.");
		return -EPERM;
	}

	/*only support flags is 0*/
	if (pm_param.flags != 0) {
		cn_dev_err("only support flags = 0 current");
		return -EINVAL;
	}

	if (addr_is_udvm(pm_param.uaddr)) {
		ret = camb_peer_get_pointer((u64)fp, pm_param.uaddr, pm_param.card_id,
					&pm_param.iova, pm_param.flags, NULL);
		if (ret) {
			cn_dev_err("get peer memory device pointer failed:%d", ret);
			return ret;
		}

		return copy_to_user((void *)arg, (void *)&pm_param, cond);
	}

	write_lock_my(&m_pinned_mem_root.rb_task_lock);
	pst_uva = __search_pst_uva(pm_param.uaddr, 0);
	if (!pst_uva) {
		cn_dev_err("uva:%#llx is invalid\n", pm_param.uaddr);
		ret = -EINVAL;
		goto out;
	}

	pst_blk = pst_uva->pst_blk;
	if (!pst_blk) {
		cn_dev_err("pst_blk is invalid\n");
		ret = -EINVAL;
		goto out;
	}

	size = pst_blk->vm_size;

	card_id = pm_param.card_id;

	ret = camb_search_ob_map(&pst_blk->ob_map_head, card_id, &ob_map);
	if (ob_map) {
		pm_param.iova = ob_map->iova + pm_param.uaddr - pst_uva->va_start;
		goto out;
	}

	ob_map = camb_init_ob_map(pst_blk->table, PAGE_ALIGN(pst_uva->vm_size),
						card_id, 0);
	if (!ob_map) {
		cn_dev_err("alloc ob_info fail, No support maybe.");
		ret = -ENOMEM;
		goto out;
	}

	/*if list_add_tail complete, and unlock, other process can read it.*/
	list_add_tail(&ob_map->list_node, &pst_blk->ob_map_head);

	pm_param.iova = ob_map->iova + pm_param.uaddr - pst_uva->va_start;
	write_unlock_my(&m_pinned_mem_root.rb_task_lock);

	/*map outbound windows*/
	ret = camb_map_ob_win(ob_map, 1);
	if (ret) {
		cn_dev_err("cfg outbound win failed.%#llx", (u64)ret);
		goto free_ob_map;
	}

	if (copy_to_user((void *)arg, (void *)&pm_param, cond)) {
		cn_dev_err("copy_to_user failed.");
		ret = -EINVAL;
		goto free_ob_map;
	}

	return ret;

free_ob_map:
	/* TODO: whether free ob_map? */
	write_lock_my(&m_pinned_mem_root.rb_task_lock);
	list_del(&ob_map->list_node);
	write_unlock_my(&m_pinned_mem_root.rb_task_lock);
	camb_release_ob_map(ob_map);
	return ret;
out:
	write_unlock_my(&m_pinned_mem_root.rb_task_lock);

	if (copy_to_user((void *)arg, (void *)&pm_param, cond)) {
		cn_dev_err("copy_to_user failed.");
	}
	return ret;
}

/*
 * the function only can be use for current task text
 * for example: ioctl
 */
int cn_pinned_mem_alloc(struct file *fp, unsigned long arg, unsigned int cond)
{
	void *pm_param = cn_kzalloc(cond, GFP_KERNEL);
	int ret;
	unsigned long va = 0;
	unsigned long size;

	if (!pm_param) {
		cn_dev_err("pm_param alloc failed.");
		return -ENOMEM;
	}

	ret = copy_from_user((void *)pm_param, (void *)arg, cond);
	if (ret) {
		cn_dev_err("copy_from_user failed.");
		ret = -EINVAL;
		goto free_pm_param;
	}

	size = GET_COMPAT_PARAM_MON(pm_param, pinned_mem, cond, size);
	if ((long)size <= 0) {
		cn_dev_err("pinned mem size : %ld invalid", (long)size);
		ret = -EINVAL;
		goto free_pm_param;
	}

	ret = cn_pinned_mem_alloc_internal(fp, &va, size, CN_MEMHOSTALLOC_DEVICEMAP);
	if (ret) {
		cn_dev_err("alloc pinned mem failed.");
		ret = -EINVAL;
		goto free_pm_param;
	}

	SET_COMPAT_PARAM_MON(pm_param, pinned_mem, cond, uaddr, (unsigned long)va);
	if (copy_to_user((void *)arg, (void *)pm_param, cond)) {
		cn_dev_err("copy_to_user failed.");
		ret = -EINVAL;
		goto free_pinned_mem;
	}

	cn_kfree(pm_param);
	return 0;

free_pinned_mem:
	cn_pinned_mem_free_internal(va, size);
free_pm_param:
	cn_kfree(pm_param);
	return ret;
}

/*
 * the function only can be use for current task text
 * for example: ioctl
 */
int cn_pinned_mem_free(struct file *fp, unsigned long arg, unsigned int cond)
{
	unsigned long va;
	unsigned long size = 0;
	int ret = -1;

	if (copy_from_user((void *)&va, (void *)arg, sizeof(va))) {
		cn_dev_err("copy_from_user failed");
		ret = -EINVAL;
		goto out;
	}

	size = remove_uva_from_tree(current->tgid, va);
	if (!size) {
		cn_dev_err("remove_uva_from_tree error: %ld.", size);
		ret = -EFAULT;
		goto out;
	}

	ret = vm_munmap(va, size);
	if (ret) {
		cn_dev_err("vm_munmap error va %lx size %lx ret: %d", va, size, ret);
		goto out;
	}
	ret = 0;
out:
	return ret;
}

int camb_pinned_mem_ipc_get_handle(struct file *fp, host_addr_t host_vaddr,
					dev_ipc_handle_t *handle)
{
	struct pinned_mem_va *pst_uva = NULL;
	unsigned long kva_handle = 0UL;
	pid_t tgid = current->tgid;

	read_lock_my(&m_pinned_mem_root.rb_task_lock);
	pst_uva = __find_pinned_mem_va(tgid, host_vaddr, true);
	if (pst_uva)
		kva_handle = pst_uva->pst_blk->kva_start;
	read_unlock_my(&m_pinned_mem_root.rb_task_lock);

	if (!kva_handle) {
		cn_dev_err("Get handle search va list failed.");
		return -EFAULT;
	}

	*handle = (dev_ipc_handle_t)kva_handle;

	return 0;
}

int cn_pinned_mem_get_handle(struct file *fp, unsigned long arg, unsigned int cond)
{
	int ret;
	unsigned long va;
	unsigned long handle;
	void *pm_param = cn_kzalloc(cond, GFP_KERNEL);

	if (!pm_param) {
		cn_dev_err("pm_param alloc failed.");
		return -ENOMEM;
	}

	ret = copy_from_user((void *)pm_param, (void *)arg, cond);
	if (ret) {
		cn_dev_err("copy_from_user failed.");
		ret = -EINVAL;
		goto free_pm_param;
	}

	va = GET_COMPAT_PARAM_MON(pm_param, pinned_mem, cond, uaddr);

	ret = camb_pinned_mem_ipc_get_handle(fp, va, (dev_ipc_handle_t *)&handle);
	if (ret)
		goto free_pm_param;

	SET_COMPAT_PARAM_MON(pm_param, pinned_mem, cond, handle, handle);

	if (copy_to_user((void *)arg, (void *)pm_param, cond)) {
		cn_dev_err("copy_to_user failed.");
		ret = -EINVAL;
		goto free_pm_param;
	}

	cn_kfree(pm_param);
	return 0;

free_pm_param:
	cn_kfree(pm_param);
	return ret;
}

int camb_pinned_mem_ipc_close_handle(struct file *fp, host_addr_t host_vaddr)
{
	unsigned long size = 0;

	size = remove_uva_from_tree(current->tgid, host_vaddr);
	if (!size) {
		cn_dev_err("remove_uva_from_tree error: %ld.", size);
		return -EFAULT;
	}

	return vm_munmap(host_vaddr, size);
}

int cn_pinned_mem_close_handle(struct file *fp, unsigned long arg, unsigned int cond)
{
	int ret;
	unsigned long handle;
	void *pm_param = cn_kzalloc(cond, GFP_KERNEL);
	unsigned long va;

	if (!pm_param) {
		cn_dev_err("pm_param alloc failed.");
		return -ENOMEM;
	}

	ret = copy_from_user((void *)pm_param, (void *)arg, cond);
	if (ret) {
		cn_dev_err("copy_from_user failed.");
		ret = -EINVAL;
		goto free_pm_param;
	}

	handle = GET_COMPAT_PARAM_MON(pm_param, pinned_mem, cond, handle);
	if (bad_address((void *)handle)) {
		cn_dev_err("Open handle failed, handle invalid.\n");
		ret = -EINVAL;
		goto free_pm_param;
	}

	va = GET_COMPAT_PARAM_MON(pm_param, pinned_mem, cond, uaddr);

	ret = camb_pinned_mem_ipc_close_handle(fp, va);
	if (ret) goto free_pm_param;

	if (copy_to_user((void *)arg, (void *)pm_param, cond)) {
		cn_dev_err("copy_to_user failed.");
		ret = -EINVAL;
		goto free_pm_param;
	}

	cn_kfree(pm_param);
	return 0;

free_pm_param:
	cn_kfree(pm_param);
	return ret;
}

int camb_pinned_mem_ipc_open_handle(struct file *fp, unsigned long kva,
			host_addr_t *host_vaddr, unsigned long *size)
{
	struct pinned_mem *pst_blk = NULL;
	struct vm_area_struct *vma = NULL;
	unsigned long va_size = 0, valid_size = 0;
	unsigned long va = 0;

	read_lock_my(&m_pinned_mem_root.rb_blk_lock);
	pst_blk = __FIND_TREE_NODE_BY_KVA(kva);
	if (pst_blk && pst_blk->kva_start == kva) {
		atomic_inc(&pst_blk->ref_cnt);
	} else {
		pst_blk = NULL;
	}
	read_unlock_my(&m_pinned_mem_root.rb_blk_lock);

	if (!pst_blk) {
		cn_dev_err("find_pinned_mem for %#lx failed", kva);
		/**
		 * OpenHandle don't input host address, find_pinned_mem_va failed
		 * because of handle input is invalid
		 **/
		return -EINVAL;
	}

	va_size = pst_blk->vm_size;

	va = vm_mmap(fp, 0, va_size, PROT_READ | PROT_WRITE, MAP_SHARED, 0);
	if (IS_ERR_VALUE(va)) {
		cn_dev_err("Open handle vm_mmap error va:%lx, size:%ld", va,
				   pst_blk->vm_size);
		return -ENOMEM;
	}

	vma = pinned_mem_find_vma(current->mm, va, va_size);
	if (!vma) {
		vm_munmap(va, va_size);
		cn_dev_err("Open handle mem alloc find vma is NULL");
		return -ENOMEM;
	}

	valid_size = insert_uva_to_tree(vma, current->tgid, pst_blk, va, va_size,
						get_hostmem_priv(fp));
	if (valid_size != va_size) {
		vm_munmap(va, va_size);
		cn_dev_err("insert_uva_to_tree size not match.\n");
		return -ENOMEM;
	}

	if (host_vaddr) *host_vaddr = va;
	if (size) *size = va_size;
	return 0;
}

int cn_pinned_mem_open_handle(struct file *fp, unsigned long arg, unsigned int cond)
{
	int ret = 0;
	unsigned long va;
	unsigned long handle;
	unsigned long va_size;
	void *pm_param = cn_kzalloc(cond, GFP_KERNEL);

	if (!pm_param) {
		cn_dev_err("pm_param alloc failed.");
		return -ENOMEM;
	}

	ret = copy_from_user((void *)pm_param, (void *)arg, cond);
	if (ret) {
		cn_dev_err("copy_from_user failed.");
		ret = -EINVAL;
		goto free_pm_param;
	}

	handle = GET_COMPAT_PARAM_MON(pm_param, pinned_mem, cond, handle);

	ret = camb_pinned_mem_ipc_open_handle(fp, handle, &va, &va_size);
	if (ret)
		goto free_pm_param;

	SET_COMPAT_PARAM_MON(pm_param, pinned_mem, cond, uaddr, va);
	SET_COMPAT_PARAM_MON(pm_param, pinned_mem, cond, size, va_size);

	if (copy_to_user((void *)arg, (void *)pm_param, cond)) {
		cn_dev_err("Open handle copy_to_user failed.");
		ret = -EFAULT;
		goto free_remove;
	}

	cn_kfree(pm_param);
	return 0;

free_remove:
	camb_pinned_mem_ipc_close_handle(fp, va);
free_pm_param:
	cn_kfree(pm_param);
	return ret;
}

int camb_pinned_get_mem_range(struct file *fp, host_addr_t host_vaddr,
			host_addr_t *base, unsigned long *size)
{
	struct pinned_mem_va *entry = NULL;
	pid_t tgid = current->tgid;

	entry = find_pinned_mem_va(tgid, host_vaddr, false);
	if (!entry) {
		cn_dev_err("Get range search va(0x%lx) list range failed.", host_vaddr);
		return -EFAULT;
	}

	if (base) *base = entry->va_start;
	if (size) *size = entry->vm_size;

	return 0;
}

int cn_pinned_mem_get_range(struct file *fp, unsigned long arg, unsigned int cond)
{
	int ret = 0;
	unsigned long va, base = 0, size = 0;
	void *pm_param = cn_kzalloc(cond, GFP_KERNEL);

	if (!pm_param) {
		cn_dev_err("pm_param alloc failed.");
		return -ENOMEM;
	}

	ret = copy_from_user((void *)pm_param, (void *)arg, cond);
	if (ret) {
		cn_dev_err("Get range copy_from_user failed.");
		ret = -EINVAL;
		goto free_pm_param;
	}

	va = GET_COMPAT_PARAM_MON(pm_param, pinned_mem, cond, uaddr);

	ret = camb_pinned_get_mem_range(fp, va, &base, &size);
	if (ret)
		goto free_pm_param;

	SET_COMPAT_PARAM_MON(pm_param, pinned_mem, cond, uaddr, base);
	SET_COMPAT_PARAM_MON(pm_param, pinned_mem, cond, size, size);

	if (copy_to_user((void *)arg, (void *)pm_param, cond)) {
		cn_dev_err("Get range copy_to_user failed.");
		ret = -EINVAL;
		goto free_pm_param;
	}

	cn_kfree(pm_param);
	return 0;

free_pm_param:
	cn_kfree(pm_param);
	return -EFAULT;
}

int cn_pinned_mem_pst_kref_get(struct pinned_mem *pst_blk)
{
	if (!pst_blk) {
		cn_dev_err("input handle is null");
		dump_stack();
		return -EINVAL;
	}

	atomic_inc(&pst_blk->k_rcnt);

	return 0;
}

int cn_pinned_mem_pst_kref_put_test(struct pinned_mem *pst_blk)
{
	if (!pst_blk) {
		cn_dev_err("input handle is null");
		dump_stack();
		return -EINVAL;
	}

	return atomic_sub_and_test(1, &pst_blk->k_rcnt);
}

/* cn_pinned_mem_get_kv_pst must running in userspace process context. */
struct pinned_mem *cn_pinned_mem_get_kv_pst(pid_t tgid,
		unsigned long uva, u64 size, unsigned long *kva)
{
	unsigned long kvaddr = 0;
	struct pinned_mem *pst_blk = NULL;
	struct pinned_mem_va *pst_uva = NULL;
	u64 uva_end = uva + size;

	if (uva_end < uva) {
		cn_dev_err("overflow: uva 0x%lx, size 0x%llx.", uva, size);
		return NULL;
	}

	read_lock_my(&m_pinned_mem_root.rb_task_lock);
	pst_uva = __find_pinned_mem_va(tgid, uva, false);
	if (!pst_uva) {
		cn_dev_err("can not find uva(0x%lx) in the pid (%ld) tree.", uva, (unsigned long)tgid);
		goto out;
	}

	if (uva_end > pst_uva->va_start + pst_uva->vm_size) {
		cn_dev_err("OutOfBound: input uva range(%#lx-%#llx), search uva range(%#lx-%#lx) no match.",
			uva, uva_end, pst_uva->va_start, pst_uva->va_start + pst_uva->vm_size);
		goto out;
	}

	pst_blk = pst_uva->pst_blk;

	atomic_inc(&pst_blk->ref_cnt);

	kvaddr = pst_blk->kva_start;
	kvaddr += uva - pst_uva->va_start;
out:
	read_unlock_my(&m_pinned_mem_root.rb_task_lock);
	*kva = kvaddr;
	return pst_blk;
}

unsigned long cn_pinned_mem_get_kv(pid_t tgid,
		unsigned long uva, u64 size)
{
	unsigned long kvaddr = 0;
	struct pinned_mem *pst_blk;

	pst_blk = cn_pinned_mem_get_kv_pst(tgid, uva, size, &kvaddr);

	return kvaddr;
}

int cn_pinned_mem_put_kv(pid_t tgid, unsigned long kvaddr)
{
	struct pinned_mem *pst_blk = NULL;
	int need_free = 0;

	read_lock_my(&m_pinned_mem_root.rb_blk_lock);
	pst_blk = __FIND_TREE_NODE_BY_KVA(kvaddr);
	if (pst_blk) {
		if (atomic_sub_and_test(1, &pst_blk->ref_cnt)) {
			need_free = 1;
		}
	}
	read_unlock_my(&m_pinned_mem_root.rb_blk_lock);

	if (need_free) {
		free_pinned_mem(&pst_blk);
	}

	return 0;
}

void cn_pinned_mem_cp_list_del(struct list_head *cp_list)
{
	struct pinned_mem_va *post = NULL, *tmp = NULL;

	list_for_each_entry_safe(post, tmp, cp_list, cp_node) {
		list_del(&post->cp_node);
		cn_pinned_mem_uva_unlocked(post->va_start);
	}
}

unsigned long
cn_pinned_mem_copy_cp_node(void *tmp_buf, int *skip, unsigned long size,
		int (*do_copy)(void *, unsigned long, unsigned long, unsigned long))
{
	struct pinned_mem_task *pst_task = NULL;
	struct pinned_mem_va *post = NULL;
	struct rb_node *p = NULL;
	pid_t tgid = current->tgid;
	unsigned long real_size = 0;
	unsigned long per_cp_node_size = camb_per_cp_node_size();

	read_lock_my(&m_pinned_mem_root.rb_task_lock);

	pst_task = __FIND_TREE_NODE_BY_TASK(tgid);
	if (pst_task) {
		p = rb_first(&pst_task->rb_uva);
		while (p != NULL) {
			post = rb_entry(p, struct pinned_mem_va, node);
			real_size += per_cp_node_size;
			/* When the real size is larger than the input size, it skips to
			 * fill in the input buffer.
			 * And we need to get the total real size, so to do it continue.
			 */
			if (*skip)
				goto do_skip;

			if (real_size > size) {
				*skip = 1;
				goto do_skip;
			}

			do_copy(tmp_buf, post->va_start, post->vm_size, CHECKPOINT_MEMORY_TYPE_HOST);
			tmp_buf += per_cp_node_size;
do_skip:
			p = rb_next(p);
		}
	}
	read_unlock_my(&m_pinned_mem_root.rb_task_lock);

	return real_size;
}

