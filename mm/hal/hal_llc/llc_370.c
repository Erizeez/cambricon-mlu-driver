/*****************************************************************************
 * NOTICE:
 * Copyright (c) 2018 Cambricon, Inc. All rights reserved.
 * All Rights Reserved.
 * Property of Cambricon, Inc.
 * This software is made available solely pursuant to the
 * terms of a Cambricon license agreement which governs its use.
 ****************************************************************************/
#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/sizes.h>

#include "cndrv_mm.h"
#include "cndrv_core.h"
#include "cndrv_debug.h"
#include "cndrv_bus.h"
#include "cndrv_commu.h"
#include "llc_common.h"
#include "../../camb_mm.h"
#include "../../include/camb_mm_rpc.h"

#define	MLU370_LLC0_BASE				0x0834A000
#define	MLU370_LLC1_BASE				0x0834B000
#define	MLU370_LLC2_BASE				0x0034A000
#define	MLU370_LLC3_BASE				0x0034B000
#define	MLU370_DIE_CFG_OFFSET			0x10000000

#define MLU370_LLC_BASE_OFS				(0x10000)
#define MLU370_LLC_CNT					(4)
/*register, and n must be an integer*/
#define MLU370_LLCx_BASE_ADDR(n)	((n) >= MLU370_LLC_CNT ? NULL : MLU370_LLC##n##_BASE)

#define MLU370_LLCx_ADDR_MAP_REG(n)	(MLU370_LLCx_BASE_ADDR(n) + 0x8c)
#define MLU370_LLCx_CAP_CFG_REG(n)	(MLU370_LLCx_BASE_ADDR(n) + 0x90)
#define MLU370_LLCx_CDS_CFG_REG(n)	(MLU370_LLCx_BASE_ADDR(n) + 0x98)


static int __get_mlu370_llc_cnt(void *pcore)
{
	int cnt = 0;
	struct cn_core_set *core = (struct cn_core_set *)pcore;

	if (core->die_cnt == 2) {
		cnt = MLU370_LLC_CNT << 1; /*the amount of cnt is double than 1 die's*/
	} else {
		cnt = MLU370_LLC_CNT;
	}

	return cnt;
}

static int mlu370_llc_maintanance(void *pcore, unsigned int action)
{
	int id = 0;
	int ret = 0;
	int loop_cnt = 0;
	struct llc_ctrl_in llc_in;
	struct llc_ctrl_ret llc_out;
	size_t llc_ret_len = sizeof(struct llc_ctrl_ret);
	struct cn_core_set *core = (struct cn_core_set *)pcore;
	struct cn_mm_set *mem_set = (struct cn_mm_set *)core->mm_set;

	if (action > 3)
		return -1;

	loop_cnt = __get_mlu370_llc_cnt(core);

	memset(&llc_out, 0x0, sizeof(struct llc_ctrl_ret));

	for (id = 0; id < loop_cnt; id++) {
		llc_in.cmd = LLC_MAINTAIN;
		llc_in.llc_id = id;
		llc_in.data[0] = action;

		ret = __mem_call_rpc(mem_set->core, mem_set->endpoint, "rpc_llc_ctrl",
				&llc_in, sizeof(struct llc_ctrl_in),
				&llc_out, &llc_ret_len, sizeof(struct llc_ctrl_ret));

		if (ret < 0) {
			cn_dev_core_err(core, "rpc_call failed with %d returnd!", ret);
			return ret;
		}

		if (llc_out.ret) {
			cn_dev_core_err(core, "LLC set timeout.\n");
			return llc_out.ret;
		}
	}

	return 0;
}

static int mlu370_llc_lock_en(void *pcore)
{
	int id = 0;
	int ret = 0;
	int loop_cnt = 0;
	struct llc_ctrl_in llc_in;
	struct llc_ctrl_ret llc_out;
	size_t llc_ret_len = sizeof(struct llc_ctrl_ret);
	struct cn_core_set *core = (struct cn_core_set *)pcore;
	struct cn_mm_set *mem_set = (struct cn_mm_set *)core->mm_set;

	memset(&llc_out, 0x0, sizeof(struct llc_ctrl_ret));

	loop_cnt = __get_mlu370_llc_cnt(core);
	for (id = 0; id < loop_cnt; id++) {
		llc_in.cmd = LLC_LOCK_EN;
		llc_in.llc_id = id;

		ret = __mem_call_rpc(mem_set->core, mem_set->endpoint, "rpc_llc_ctrl",
				&llc_in, sizeof(struct llc_ctrl_in),
				&llc_out, &llc_ret_len, sizeof(struct llc_ctrl_ret));

		if (ret < 0) {
			cn_dev_core_err(core, "rpc_call failed with %d returnd!", ret);
			return ret;
		}

		if (llc_out.ret) {
			cn_dev_core_err(core, "LLC set timeout, ret = %d.\n", llc_out.ret);
			return llc_out.ret;
		}
	}

	return 0;
}

static int mlu370_llc_lock_dis(void *pcore)
{
	int id = 0;
	int ret = 0;
	int loop_cnt = 0;
	struct llc_ctrl_in llc_in;
	struct llc_ctrl_ret llc_out;
	size_t llc_ret_len = sizeof(struct llc_ctrl_ret);
	struct cn_core_set *core = (struct cn_core_set *)pcore;
	struct cn_mm_set *mem_set = (struct cn_mm_set *)core->mm_set;

	memset(&llc_out, 0x0, sizeof(struct llc_ctrl_ret));

	loop_cnt = __get_mlu370_llc_cnt(core);
	for (id = 0; id < loop_cnt; id++) {
		llc_in.cmd = LLC_LOCK_DIS;
		llc_in.llc_id = id;

		ret = __mem_call_rpc(mem_set->core, mem_set->endpoint, "rpc_llc_ctrl",
				&llc_in, sizeof(struct llc_ctrl_in),
				&llc_out, &llc_ret_len, sizeof(struct llc_ctrl_ret));

		if (ret < 0) {
			cn_dev_core_err(core, "rpc_call failed with %d returnd!", ret);
			return ret;
		}

		if (llc_out.ret) {
			cn_dev_core_err(core, "LLC set timeout, ret = %d.\n", llc_out.ret);
			return llc_out.ret;
		}
	}

	return 0;
}

static int mlu370_llc_lock_clr(void *pcore)
{
	int id = 0;
	int ret = 0;
	int loop_cnt = 0;
	struct llc_ctrl_in llc_in;
	struct llc_ctrl_ret llc_out;
	size_t llc_ret_len = sizeof(struct llc_ctrl_ret);
	struct cn_core_set *core = (struct cn_core_set *)pcore;
	struct cn_mm_set *mem_set = (struct cn_mm_set *)core->mm_set;

	memset(&llc_out, 0x0, sizeof(struct llc_ctrl_ret));

	loop_cnt = __get_mlu370_llc_cnt(core);
	for (id = 0; id < loop_cnt; id++) {
		llc_in.cmd = LLC_LOCK_CLR;
		llc_in.llc_id = id;

		ret = __mem_call_rpc(mem_set->core, mem_set->endpoint, "rpc_llc_ctrl",
				&llc_in, sizeof(struct llc_ctrl_in),
				&llc_out, &llc_ret_len, sizeof(struct llc_ctrl_ret));

		if (ret < 0) {
			cn_dev_core_err(core, "rpc_call failed with %d returnd!", ret);
			return ret;
		}

		if (llc_out.ret) {
			cn_dev_core_err(core, "LLC set timeout, ret = %d.\n", llc_out.ret);
			return llc_out.ret;
		}
	}

	return 0;
}

static int mlu370_llc_lock_set_ways(void *pcore, unsigned int ways)
{
	int id = 0;
	int ret = 0;
	int loop_cnt = 0;
	struct llc_ctrl_in llc_in;
	struct llc_ctrl_ret llc_out;
	size_t llc_ret_len = sizeof(struct llc_ctrl_ret);
	struct cn_core_set *core = (struct cn_core_set *)pcore;
	struct cn_mm_set *mem_set = (struct cn_mm_set *)core->mm_set;

	if (ways > 2) {
		cn_dev_core_warn(core,
			"input ways(%d) is out of current platform maximum lock ways(2), use maximum value as default", ways);
		ways = 2;
	}

	memset(&llc_out, 0x0, sizeof(struct llc_ctrl_ret));

	loop_cnt = __get_mlu370_llc_cnt(core);
	for (id = 0; id < loop_cnt; id++) {
		llc_in.cmd = LLC_LOCK_SET_WAYS;
		llc_in.llc_id = id;
		llc_in.data[0] = ways;

		ret = __mem_call_rpc(mem_set->core, mem_set->endpoint, "rpc_llc_ctrl",
				&llc_in, sizeof(struct llc_ctrl_in),
				&llc_out, &llc_ret_len, sizeof(struct llc_ctrl_ret));

		if (ret < 0) {
			cn_dev_core_err(core, "rpc_call failed with %d returnd!", ret);
			return ret;
		}

		if (llc_out.ret) {
			cn_dev_core_err(core, "LLC set timeout, ret = %d.\n", llc_out.ret);
			return llc_out.ret;
		}
	}

	return 0;
}

static int mlu370_llc_lock_get_ways(void *pcore, unsigned int *ways)
{
	int id = 0;
	int ret = 0;
	int loop_cnt = 0;
	struct llc_ctrl_in llc_in;
	struct llc_ctrl_ret llc_out;
	size_t llc_ret_len = sizeof(struct llc_ctrl_ret);
	struct cn_core_set *core = (struct cn_core_set *)pcore;
	struct cn_mm_set *mem_set = (struct cn_mm_set *)core->mm_set;

	if (ways == NULL) {
		return -1;
	}

	memset(&llc_out, 0x0, sizeof(struct llc_ctrl_ret));

	loop_cnt = __get_mlu370_llc_cnt(core);
	for (id = 0; id < loop_cnt; id++) {
		llc_in.cmd = LLC_LOCK_GET_WAYS;
		llc_in.llc_id = id;

		ret = __mem_call_rpc(mem_set->core, mem_set->endpoint, "rpc_llc_ctrl",
				&llc_in, sizeof(struct llc_ctrl_in),
				&llc_out, &llc_ret_len, sizeof(struct llc_ctrl_ret));

		if (ret < 0) {
			cn_dev_core_err(core, "rpc_call failed with %d returnd!", ret);
			return ret;
		}

		if (llc_out.ret) {
			cn_dev_core_err(core, "LLC set timeout, ret = %d.\n", llc_out.ret);
			return llc_out.ret;
		}

		ways[id] = llc_out.data[0];
	}

	return 0;
}

void mlu370_llc_ops_register(void *ops)
{
	struct llc_ops *llc_ops = (struct llc_ops *)ops;

	if (llc_ops) {
		llc_ops->llc_cds_enable = NULL;
		llc_ops->llc_remap_set = NULL;
		llc_ops->llc_maintanance = mlu370_llc_maintanance;
		llc_ops->llc_lock_en = mlu370_llc_lock_en;
		llc_ops->llc_lock_dis = mlu370_llc_lock_dis;
		llc_ops->llc_lock_set_ways = mlu370_llc_lock_set_ways;
		llc_ops->llc_lock_get_ways = mlu370_llc_lock_get_ways;
		llc_ops->llc_lock_clr = mlu370_llc_lock_clr;
	}
}
