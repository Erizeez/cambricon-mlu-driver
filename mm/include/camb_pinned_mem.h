/*****************************************************************************
 * NOTICE:
 * Copyright (c) 2018 Cambricon, Inc. All rights reserved.
 * All Rights Reserved.
 * Property of Cambricon, Inc.
 * This software is made available solely pursuant to the
 * terms of a Cambricon license agreement which governs its use.
 ****************************************************************************/
#ifndef __CAMBRICON_MM_PINNED_MEM_H__
#define __CAMBRICON_MM_PINNED_MEM_H__

int camb_pinned_mem_ipc_get_handle(struct file *fp, host_addr_t host_vaddr,
			dev_ipc_handle_t *handle);
int camb_pinned_mem_ipc_open_handle(struct file *fp, unsigned long kva,
			host_addr_t *host_vaddr, unsigned long *size);
int camb_pinned_mem_ipc_close_handle(struct file *fp, host_addr_t host_vaddr);
int camb_pinned_get_mem_range(struct file *fp, host_addr_t host_vaddr,
			host_addr_t *base, unsigned long *size);

unsigned long cn_pinned_mem_copy_cp_node(void *buf, int *skip, unsigned long size,
		int (*do_copy)(void *, unsigned long, unsigned long, unsigned long));

#endif /* __CAMBRICON_MM_PINNED_MEM_H__ */
