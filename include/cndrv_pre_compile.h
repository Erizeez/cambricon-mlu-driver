/************************************************************************
 *  @file cndrv_pre_compile.h
 *
 *  @brief For cndrv_host pre_compile.
 **************************************************************************/

#ifndef __CNDRV_PRE_COMPILE_H
#define __CNDRV_PRE_COMPILE_H

#include <linux/version.h>
#include <linux/dma-mapping.h>
#include <linux/fdtable.h>
#include <linux/sched.h>

#if LINUX_VERSION_CODE >= KERNEL_VERSION(3, 10, 0)
#include <linux/proc_fs.h>
#ifndef PDE_DATA
#define PDE_DATA pde_data
#endif
#endif
#include "functions.h"
#include "generic.h"
#include "macros.h"
#include "symbols.h"
#include "types.h"

#if defined(CN_PRECOMPILE_TIME_TO_TM)
	#define cn_time64_to_tm time_to_tm
#elif defined(CN_PRECOMPILE_TIME64_TO_TM)
	#define cn_time64_to_tm time64_to_tm
#else
	#define cn_time64_to_tm time64_to_tm
#endif

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 5, 0)
	/* Linux 6.5 removed the vmas argument from the local GUP helper and
	 * the task argument from get_user_pages_remote(). */
	#define cn_get_user_pages(start, nr_pages, flags, pages, vmas) \
		get_user_pages(start, nr_pages, flags, pages)
	#define cn_get_user_pages_remote(tsk, mm, start, nr_pages, flags, pages, vmas, locked) \
		get_user_pages_remote(mm, start, nr_pages, flags, pages, locked)
#elif defined(CN_PRECOMPILE_GET_USER_PAGES_HAS_GUP_FLAGS_ARGS)
		#define cn_get_user_pages get_user_pages
	#elif defined(CN_PRECOMPILE_GET_USER_PAGES_HAS_4_ARGS)
		#define cn_get_user_pages(start, nr_pages, flags, pages, vmas) \
			get_user_pages(start, nr_pages, flags, pages)
#elif defined(CN_PRECOMPILE_GET_USER_PAGES_HAS_WRITE_AND_FORCE_ARGS)
	#define cn_get_user_pages(start, nr_pages, flags, pages, vmas)\
		get_user_pages(start, nr_pages, flags, 0, pages, vmas)
#elif defined(CN_PRECOMPILE_GET_USER_PAGES_HAS_TASK_STRUCT_AND_GUP_FLAGS_ARGS)
	#define cn_get_user_pages(start, nr_pages, flags, pages, vmas)\
		get_user_pages(current, current->mm, start, nr_pages, flags, pages, vmas)
#elif defined(CN_PRECOMPILE_GET_USER_PAGES_HAS_TASK_STRUCT_WRITE_AND_FORCE_ARGS)
	#define cn_get_user_pages(start, nr_pages, flags, pages, vmas)\
		get_user_pages(current, current->mm, start, nr_pages, flags, 0, pages, vmas)
#else
	#define cn_get_user_pages get_user_pages
#endif

#if LINUX_VERSION_CODE < KERNEL_VERSION(6, 5, 0) && defined(CN_PRECOMPILE_GET_USER_PAGES_REMOTE_PRESENT)
	#if defined(CN_PRECOMPILE_GET_USER_PAGES_REMOTE_HAS_LOCKED_AND_GUP_FLAGS_ARGS)
		#define cn_get_user_pages_remote get_user_pages_remote
	#elif defined(CN_PRECOMPILE_GET_USER_PAGES_REMOTE_HAS_GUP_FLAGS_ARGS)
		#define cn_get_user_pages_remote(tsk, mm, start, nr_pages, flags, pages, vmas, locked)\
			get_user_pages_remote(tsk, mm, start, nr_pages, flags, pages, vmas)
	#elif defined(CN_PRECOMPILE_GET_USER_PAGES_REMOTE_HAS_WRITE_AND_FORCE_ARGS)
		#define cn_get_user_pages_remote(tsk, mm, start, nr_pages, flags, pages, vmas, locked)\
			get_user_pages_remote(tsk, mm, start, nr_pages, flags, 0, pages, vmas)
	#elif defined(CN_PRECOMPILE_GET_USER_PAGES_REMOTE_NO_TASK_ARGS)
		#define cn_get_user_pages_remote(tsk, mm, start, nr_pages, flags, pages, vmas, locked)\
			get_user_pages_remote(mm, start, nr_pages, flags, pages, vmas, locked)
	#elif defined(CN_PRECOMPILE_GET_USER_PAGES_REMOTE_HAS_MM_AND_LOCKED_ARGS)
		#define cn_get_user_pages_remote(tsk, mm, start, nr_pages, flags, pages, vmas, locked) \
			get_user_pages_remote(mm, start, nr_pages, flags, pages, locked)
	#else
		#define cn_get_user_pages_remote get_user_pages_remote
	#endif
#elif LINUX_VERSION_CODE < KERNEL_VERSION(6, 5, 0)
	#if defined(CN_PRECOMPILE_GET_USER_PAGES_HAS_TASK_STRUCT_AND_GUP_FLAGS_ARGS)
		#define cn_get_user_pages_remote(tsk, mm, start, nr_pages, flags, pages, vmas, locked)\
			get_user_pages(tsk, mm, start, nr_pages, flags, pages, vmas)
	#elif defined(CN_PRECOMPILE_GET_USER_PAGES_HAS_TASK_STRUCT_WRITE_AND_FORCE_ARGS)
		#define cn_get_user_pages_remote(tsk, mm, start, nr_pages, flags, pages, vmas, locked)\
			get_user_pages(tsk, mm, start, nr_pages, flags, 0, pages, vmas)
	#endif
#endif

#if defined(CN_PRECOMPILE_ACCESS_OK_HAS_TYPE)
	#define cn_access_ok(type, addr, size) access_ok(type, addr, size)
#elif defined(CN_PRECOMPILE_ACCESS_OK_NO_TYPE) || LINUX_VERSION_CODE >= KERNEL_VERSION(5, 0, 0)
	#define cn_access_ok(type, addr, size) access_ok(addr, size)
#endif

#ifndef VERIFY_READ
#define VERIFY_READ 0
#endif
#ifndef VERIFY_WRITE
#define VERIFY_WRITE 1
#endif

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 0, 0)
	#define cn_vm_map_ram(pages, page_cnt, node, prot) \
		vm_map_ram(pages, page_cnt, node)
#elif defined(CN_PRECOMPILE_VM_MAP_RAM_HAS_PROT)
	#define cn_vm_map_ram vm_map_ram
#elif defined(CN_PRECOMPILE_VM_MAP_RAM_NO_PROT)
	#define cn_vm_map_ram(pages, page_cnt, node, prot) \
		vm_map_ram(pages, page_cnt, node)
#endif

#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 8, 0)
	#define cn_mmap_read_lock mmap_read_lock
	#define cn_mmap_read_unlock mmap_read_unlock
#elif defined(CN_PRECOMPILE_MMAP_READ_LOCK_MMAP_LOCK)
	#define cn_mmap_read_lock mmap_read_lock
	#define cn_mmap_read_unlock mmap_read_unlock
#elif defined(CN_PRECOMPILE_MMAP_READ_LOCK_MMAP_SEM)
	#define cn_mmap_read_lock(mm) down_read(&mm->mmap_sem)
	#define cn_mmap_read_unlock(mm) up_read(&mm->mmap_sem)
#endif

#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 8, 0)
	#define cn_mmap_write_lock mmap_write_lock
	#define cn_mmap_write_unlock mmap_write_unlock
#elif defined(CN_PRECOMPILE_MMAP_WRITE_LOCK_MMAP_LOCK)
	#define cn_mmap_write_lock mmap_write_lock
	#define cn_mmap_write_unlock mmap_write_unlock
#elif defined(CN_PRECOMPILE_MMAP_WRITE_LOCK_MMAP_SEM)
	#define cn_mmap_write_lock(mm) down_write(&mm->mmap_sem)
	#define cn_mmap_write_unlock(mm) up_write(&mm->mmap_sem)
#endif

#if defined(CN_PRECOMPILE_MAP_VM_AREA_OLD)
	#define cn_map_vm_area(area, prot, pages) map_vm_area(area, prot, &pages)
#elif defined(CN_PRECOMPILE_MAP_VM_AREA_PAGES)
	#define cn_map_vm_area map_vm_area
#endif

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 8, 0)
	/* fcheck() is no longer exported.  Keep the old RCU lifetime semantics;
	 * callers already hold rcu_read_lock() around this lookup. */
	#define cn_fcheck(fd) files_lookup_fd_raw(current->files, fd)
#elif defined(CN_PRECOMPILE_FCHECK)
	#define cn_fcheck fcheck
#elif defined(CN_PRECOMPILE_FCHECK_LOOKUP_FD_RCU)
	#define cn_fcheck lookup_fd_rcu
#endif

#if defined(CN_PRECOMPILE_PCI_CLEANUP_AER_UNCORRECT_ERROR_STATUS)
	#define cn_pci_cleanup_aer_uncorrect_error_status pci_cleanup_aer_uncorrect_error_status
#elif defined(CN_PRECOMPILE_PCI_AER_CLEAR_NONFATAL_STATUS) || LINUX_VERSION_CODE >= KERNEL_VERSION(4, 13, 0)
	#define cn_pci_cleanup_aer_uncorrect_error_status pci_aer_clear_nonfatal_status
#endif

/* The pci_* DMA helpers were removed in favour of the generic DMA API. */
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 0, 0)
	#define pci_set_dma_mask(pdev, mask) dma_set_mask(&(pdev)->dev, mask)
	#define pci_set_consistent_dma_mask(pdev, mask) \
		dma_set_coherent_mask(&(pdev)->dev, mask)
	#define pci_free_consistent(pdev, size, cpu_addr, dma_handle) \
		dma_free_coherent(&(pdev)->dev, size, cpu_addr, dma_handle)
	/* AER is managed by the PCI core on current kernels. */
	#define pci_disable_pcie_error_reporting(pdev) do { } while (0)
#endif

static inline struct class *cn_class_create(const char *name)
{
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 4, 0)
	return class_create(name);
#else
	return class_create(THIS_MODULE, name);
#endif
}

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 0, 0)
#define cn_eventfd_signal(ctx) eventfd_signal(ctx)
#define cn_vm_flags_set(vma, flags) vm_flags_set(vma, flags)
#define cn_iommu_map(domain, iova, paddr, size, prot) \
	iommu_map(domain, iova, paddr, size, prot, GFP_KERNEL)
#else
#define cn_eventfd_signal(ctx) eventfd_signal(ctx, 1)
#define cn_vm_flags_set(vma, flags) ((vma)->vm_flags |= (flags))
#define cn_iommu_map(domain, iova, paddr, size, prot) \
	iommu_map(domain, iova, paddr, size, prot)
#endif

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 0, 0)
	#define CN_CLEAR_CPUMASK(a) cpumask_clear_cpu(a, &current->cpus_mask)
#elif defined(CN_PRECOMPILE_CPUMASK_CLEAR_CPU_CPUS_MASK)
	#define CN_CLEAR_CPUMASK(a) cpumask_clear_cpu(a, &current->cpus_mask)
#elif defined(CN_PRECOMPILE_CPUMASK_CLEAR_CPU_CPUS_ALLOWED)
	#define CN_CLEAR_CPUMASK(a) cpumask_clear_cpu(a, &current->cpus_allowed)
#endif

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 0, 0)
	#define cn_topology_sibling_cpumask(cpu) topology_sibling_cpumask(cpu)
#elif defined(CN_PRECOMPILE_TOPOLOGY_SIBLING_CPUMASK)
	#define cn_topology_sibling_cpumask(cpu) topology_sibling_cpumask(cpu)
#elif defined(CN_PRECOMPILE_TOPOLOGY_THREAD_CPUMASK)
	#define cn_topology_sibling_cpumask(cpu) topology_thread_cpumask(cpu)
#endif

#if LINUX_VERSION_CODE >= KERNEL_VERSION(4, 14, 0) || defined(CN_PRECOMPILE_KERNEL_READ)
	#define cn_fs_write(file, buf, count, pos) kernel_write(file, buf, count, pos)
	#define cn_fs_read(file, buf, count, pos) kernel_read(file, buf, count, pos)
#else
	#define cn_fs_write(file, buf, count, pos) vfs_write(file, buf, count, pos)
	#define cn_fs_read(file, buf, count, pos) vfs_read(file, buf, count, pos)
#endif

#endif
