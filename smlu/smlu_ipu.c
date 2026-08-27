#include <linux/list.h>
#include <linux/fs.h>
#include <linux/spinlock.h>
#include <linux/mutex.h>
#include <linux/signal.h>
#include <linux/sched.h>
#include <linux/types.h>
#include <linux/semaphore.h>
#include <linux/delay.h>
#include <linux/sched.h>
#include <linux/kernel.h>
#include <linux/ioctl.h>
#include <linux/rbtree.h>
#include <linux/pid.h>
#include <linux/pid_namespace.h>

#include "smlu_internal.h"

/* insert_smlucg_rb_node */
//INSERT_RB_NODE_OPS(smlu_cgroup, active_ns, smlucg);
/* delete_smlucg_rb_node */
//DELETE_RB_NODE_OPS(smlu_cgroup, smlucg);
/* search_smlucg_rb_node */
//SEARCH_RB_NODE_OPS(smlu_cgroup, active_ns, smlucg);

/* APIs for ipu to charge/uncharge specific resources, set ipu cluster affinity */
int ipucg_try_charge(struct cn_core_set *core, void *fp, __u64 usage)
{
	//TODO
	return 0;
}
void ipucg_uncharge(struct cn_core_set *core, void *fp, __u64 usage)
{
	//TODO
}

struct smlu_cgroup_subsys ipu_cgrp_subsys = {

	.css_try_charge	= ipucg_try_charge,
	.css_uncharge	= ipucg_uncharge,
};

