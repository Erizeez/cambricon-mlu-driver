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
SEARCH_RB_NODE_OPS(smlu_cgroup, active_ns, smlucg);

#define __update_pid_info_node(fp, ops, size) \
do { \
	struct file *filp = (struct file *)fp; \
	struct fp_priv_data *priv_data; \
	struct pid_info_s *pid_info_node; \
	if ((filp) && (filp)->private_data) { \
		priv_data = (filp)->private_data; \
		pid_info_node = priv_data->pid_info_node; \
		__sync_##ops##_and_fetch(&pid_info_node->phy_usedsize, (size)); \
		__sync_##ops##_and_fetch(&pid_info_node->vir_usedsize, (size)); \
	} \
} while (0)

/* APIs for mem to charge/uncharge specific resources */
int memcg_try_charge(struct cn_core_set *core, void *fp, __u64 usage)
{
	struct smlu_set *smlu_set = core->smlu_set;
	struct smlu_cgroup *smlu_cgroup;
	struct pid_namespace *ns;
	__u64 new, quota;
	int ret = 0;

	if (unlikely(!fp))
		ns = task_active_pid_ns(current);
	else {
		struct file *filp = (struct file *)fp;
		struct fp_priv_data *priv_data = filp->private_data;
		struct pid_info_s *pid_info_node = priv_data->pid_info_node;

		ns = pid_info_node->active_ns;
	}

	write_lock(&smlu_set->cg_lock);
	smlu_cgroup = search_smlucg_rb_node(&smlu_set->ns_tree, ns);
	if (!smlu_cgroup) {
		cn_dev_core_err(core, "need create smlu instances and open /dev/cambricon-caps/dev%d_miX first",
			core->pf_idx);
		ret = -ESRCH;
		goto err;
	}

	new = smlu_cgroup->resources[mem_cgrp_id].usage + usage;
	quota = smlu_cgroup->resources[mem_cgrp_id].max * (100 + smlu_cgroup->resources[mem_cgrp_id].factor) / 100;
	if (new > quota) {
		/* TODO device memory cgroup oom dump */
		cn_dev_core_err_limit(core, "current usage 0x%llx, req 0x%llx, quota 0x%llx:0x%llx",
			 smlu_cgroup->resources[mem_cgrp_id].usage, usage, smlu_cgroup->resources[mem_cgrp_id].max, quota);
		ret = -ENOMEM;
		goto err;
	} else {
		smlu_cgroup->resources[mem_cgrp_id].usage = new;
		/* TODO smlu_cgroup use individual struct pid_info_s */
		//__update_pid_info_node(fp, add, usage);
	}

err:
	write_unlock(&smlu_set->cg_lock);
	return ret;
}
void memcg_uncharge(struct cn_core_set *core, void *fp, __u64 usage)
{
	struct smlu_set *smlu_set = core->smlu_set;
	struct smlu_cgroup *smlu_cgroup;
	struct pid_namespace *ns;

	if (unlikely(!fp))
		ns = task_active_pid_ns(current);
	else {
		struct file *filp = (struct file *)fp;
		struct fp_priv_data *priv_data = filp->private_data;
		struct pid_info_s *pid_info_node = priv_data->pid_info_node;

		ns = pid_info_node->active_ns;
	}

	write_lock(&smlu_set->cg_lock);
	smlu_cgroup = search_smlucg_rb_node(&smlu_set->ns_tree, ns);
	if (!smlu_cgroup) {
		cn_dev_core_err(core, "need create smlu instances and open /dev/cambricon-caps/dev%d_miX first",
			core->pf_idx);
		goto out;
	}

	smlu_cgroup->resources[mem_cgrp_id].usage -= usage;
	/* TODO smlu_cgroup use individual struct pid_info_s */
	//__update_pid_info_node(fp, sub, usage);
out:
	write_unlock(&smlu_set->cg_lock);
}

/**
 * memcg_offline - cgroup css_offline callback
 *
 * This function is called when @css is about to go away and responsible
 * for shooting down all memcg associated with @css. As part of that it
 * marks all the resource pool entries to max value, so that when resources are
 * uncharged, associated resource pool can be freed as well.
 */
static int memcg_offline(struct cn_core_set *core)
{
	//set_all_resource_max_limit(core);

	return 0;
}

struct smlu_cgroup_subsys mem_cgrp_subsys = {
	.css_offline	= memcg_offline,
	.css_try_charge	= memcg_try_charge,
	.css_uncharge	= memcg_uncharge,
};

