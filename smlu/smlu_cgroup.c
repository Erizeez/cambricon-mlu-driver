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
#include <linux/bitops.h>
#include <linux/rbtree.h>
#include <linux/pid.h>
#include <linux/pid_namespace.h>

#include "smlu_internal.h"

/* insert_smlucg_rb_node */
INSERT_RB_NODE_OPS(smlu_cgroup, active_ns, smlucg);
/* delete_smlucg_rb_node */
DELETE_RB_NODE_OPS(smlu_cgroup, smlucg);
/* search_smlucg_rb_node */
SEARCH_RB_NODE_OPS(smlu_cgroup, active_ns, smlucg);

/*
 * update active_ns while opened.
 */
static int smlu_cap_open(struct inode *inode, struct file *fp)
{
	struct cnhost_minor *minor;
	struct cn_core_set *core;
	struct smlu_set *smlu_set;
	struct smlu_cgroup *smlu_cgroup, *tmp;
	int ret = 0;

	cn_dev_debug(">>>>>>>>>>");
	minor = cnhost_dev_minor_acquire(imajor(inode), iminor(inode));
	if (IS_ERR(minor))
		return PTR_ERR(minor);

	smlu_cgroup = (struct smlu_cgroup *)(minor->dev->dev_private);
	fp->private_data = smlu_cgroup;

	core = smlu_cgroup->core;

	/* smlu could be turn off without destroy cap node. (only if nobody open devnode) */
	if (!cn_is_smlu_en(core))
		return 0;

	smlu_set = core->smlu_set;

	/* concurrency */
	mutex_lock(&smlu_cgroup->open_lock);
	if (smlu_cgroup->active_ns && (smlu_cgroup->active_ns != task_active_pid_ns(current))) {
		cn_dev_core_err(core, "this cap_node: %s had binded other namespace, current namespace:%px ",
			dev_name(minor->kdev), task_active_pid_ns(current));
		ret = -EBUSY;
		mutex_unlock(&smlu_cgroup->open_lock);
		goto release_minor;
	}
	if (!smlu_cgroup->active_ns)
		smlu_cgroup->active_ns = task_active_pid_ns(current);
	else if (smlu_cgroup->active_ns == task_active_pid_ns(current)) {
		cn_dev_core_debug(core, "cap_node: %s already binded this namespace",
			dev_name(minor->kdev));
		mutex_unlock(&smlu_cgroup->open_lock);
		return 0;
	}
	mutex_unlock(&smlu_cgroup->open_lock);

	write_lock(&smlu_set->cg_lock);
	tmp = search_smlucg_rb_node(&smlu_set->ns_tree, smlu_cgroup->active_ns);
	if (!tmp) {
		cn_dev_core_info(core, "cap_node: %s now bind namespace:%px", dev_name(minor->kdev), smlu_cgroup->active_ns);
		/* insert smlu_cgroup to rbtree */
		insert_smlucg_rb_node(&smlu_set->ns_tree, smlu_cgroup);
	} else {
		/* all resources quota are in one cap now, cause driver-api only open one cap while smlu_enable/mim_enable */
		cn_dev_core_err(core, "this namespace already binded a cap:%s!", dev_name(tmp->minor->kdev));
		ret = -EEXIST;
		goto err_unlock;
	}
	write_unlock(&smlu_set->cg_lock);

	cn_dev_debug("<<<<<<<<<<");
	return 0;

err_unlock:
	write_unlock(&smlu_set->cg_lock);
release_minor:
	cnhost_dev_minor_release(minor);
	return ret;
}

static int smlu_cap_close(struct inode *inode, struct file *fp)
{
	struct smlu_cgroup *smlu_cgroup = fp->private_data;

	fp->private_data = NULL;
	cnhost_dev_minor_release(smlu_cgroup->minor);
	cn_dev_debug("<<<<<<<<<<");
	return 0;
}

/* query from cndev_card_get_smlu_info_common(), so not provide ioctl here */
static const struct file_operations smlu_cgroup_fops = {
	.owner = THIS_MODULE,
	.open = smlu_cap_open,
	.release = smlu_cap_close,
};

static const struct cnhost_driver cndrv_smlu_cgroup_drv = {
	.fops = &smlu_cgroup_fops,
	.name = "cambricon-cap",
};

/*
 * 1.new a smlu_cgroup to stashed quota data, add to the total.usage, all partitions must < total.max resource.
 * 2.add a device node.
 * [in] resource quota data.
 * [out] minor as smlu instance id.
 */
int cn_smlu_cap_node_init(struct cn_core_set *core, struct cndev_smlu_cgroup_info *res)
{
	struct smlu_cgroup *smlu_cgroup, *tmp;
	struct cnhost_device *ddev;
	struct smlu_set *smlu_set;
	int ret = 0;

	if (unlikely(!core) || !cn_is_smlu_support(core)) {
		cn_dev_err("core invalid");
		return -EINVAL;
	}

	if (!cn_is_host_ns()) {
		cn_dev_core_err(core, "Denied create mlu_cap node in docker");
		return -EACCES;
	}

	smlu_cgroup = cn_kzalloc(sizeof(struct smlu_cgroup), GFP_KERNEL);
	if (!smlu_cgroup) {
		cn_dev_core_err(core, "smlu_cgroup alloc failed");
		return -ENOMEM;
	}

	smlu_set = core->smlu_set;

	write_lock(&smlu_set->quota_lock);
	if (res->cgroup_item[SMLU_IPU][SMLU_MAX]) {
		/* ipu_util percentage */
		__u64 remain = smlu_set->total[ipu_cgrp_id].max - smlu_set->total[ipu_cgrp_id].usage;
		__u64 total_quota = smlu_set->total[ipu_cgrp_id].max * (100 + SMLU_MAX_OVERCOMMIT_FACTOR) / 100;
		__u64 req_quota = 0;
		__u64 remain_quota = 0;

		spin_lock(&smlu_set->caps_lock);
		list_for_each_entry(tmp, &smlu_set->caps_head, cap_node) {
			remain_quota += tmp->resources[ipu_cgrp_id].max * (100 + tmp->resources[mem_cgrp_id].factor) / 100;
		}
		spin_unlock(&smlu_set->caps_lock);

		remain_quota = total_quota - remain_quota;
		req_quota = res->cgroup_item[SMLU_IPU][SMLU_MAX] * (100 + res->factor) / 100;

		if (res->cgroup_item[SMLU_IPU][SMLU_MAX] <= remain && req_quota <= remain_quota) {
			smlu_set->total[ipu_cgrp_id].usage += res->cgroup_item[SMLU_IPU][SMLU_MAX];
			smlu_cgroup->resources[ipu_cgrp_id].max = res->cgroup_item[SMLU_IPU][SMLU_MAX];
			smlu_cgroup->resources[ipu_cgrp_id].factor = res->factor;
			cn_dev_core_info(core, "smlu add cap:ipu %lld, remain:%lld",
					res->cgroup_item[SMLU_IPU][SMLU_MAX], remain - res->cgroup_item[SMLU_IPU][SMLU_MAX]);
		} else {
			cn_dev_core_err(core, "smlu_cap ipu exceed! req=%lld:%lld, total=%lld:%lld, avail=%lld:%lld",
					res->cgroup_item[SMLU_IPU][SMLU_MAX], req_quota,
					smlu_set->total[ipu_cgrp_id].max, total_quota,
					remain, remain_quota);
			ret = -ENOSPC;
			write_unlock(&smlu_set->quota_lock);
			goto err_update;
		}
	} else {
		smlu_cgroup->resources[ipu_cgrp_id].max = smlu_set->total[ipu_cgrp_id].max;
		smlu_cgroup->resources[ipu_cgrp_id].factor = 0;
	}

	if (res->cgroup_item[SMLU_MEM][SMLU_MAX]) {
		__u64 remain = smlu_set->total[mem_cgrp_id].max - smlu_set->total[mem_cgrp_id].usage;
		__u64 total_quota = smlu_set->total[mem_cgrp_id].max * (100 + SMLU_MAX_OVERCOMMIT_FACTOR) / 100;
		__u64 req_quota = 0;
		__u64 remain_quota = 0;

		spin_lock(&smlu_set->caps_lock);
		list_for_each_entry(tmp, &smlu_set->caps_head, cap_node) {
			remain_quota += tmp->resources[mem_cgrp_id].max * (100 + tmp->resources[mem_cgrp_id].factor) / 100;
		}
		spin_unlock(&smlu_set->caps_lock);

		remain_quota = total_quota - remain_quota;
		req_quota = res->cgroup_item[SMLU_MEM][SMLU_MAX] * (100 + res->factor) / 100;

		if (res->cgroup_item[SMLU_MEM][SMLU_MAX] <= remain && req_quota <= remain_quota) {
			smlu_set->total[mem_cgrp_id].usage += res->cgroup_item[SMLU_MEM][SMLU_MAX];
			smlu_cgroup->resources[mem_cgrp_id].max = res->cgroup_item[SMLU_MEM][SMLU_MAX];
			smlu_cgroup->resources[mem_cgrp_id].factor = res->factor;
			cn_dev_core_info(core, "smlu add cap:mem %lld, remain:%lld",
					res->cgroup_item[SMLU_MEM][SMLU_MAX], remain - res->cgroup_item[SMLU_MEM][SMLU_MAX]);
		} else {
			cn_dev_core_err(core, "smlu_cap mem exceed! req=%lld:%lld, total=%lld:%lld, avail=%lld:%lld",
					res->cgroup_item[SMLU_MEM][SMLU_MAX], req_quota,
					smlu_set->total[mem_cgrp_id].max, total_quota,
					remain, remain_quota);
			ret = -ENOSPC;
			/* restore */
			smlu_set->total[ipu_cgrp_id].usage -= res->cgroup_item[SMLU_IPU][SMLU_MAX];
			write_unlock(&smlu_set->quota_lock);
			goto err_update;
		}
	} else {
		smlu_cgroup->resources[mem_cgrp_id].max = smlu_set->total[mem_cgrp_id].max;
		smlu_cgroup->resources[mem_cgrp_id].factor = 0;
	}
	write_unlock(&smlu_set->quota_lock);

	/* add device node */
	ddev = cnhost_dev_alloc(&cndrv_smlu_cgroup_drv, smlu_cgroup, CNHOST_DEV_MINOR_SMLU_CAP, core->pf_idx, 0);
	if (IS_ERR(ddev)) {
		ret = PTR_ERR(ddev);
		goto err_update;
	}
	ret = cnhost_dev_register(ddev, 0);
	if (ret)
		goto err_put;

	spin_lock(&smlu_set->caps_lock);
	list_add_tail(&smlu_cgroup->cap_node, &smlu_set->caps_head);
	spin_unlock(&smlu_set->caps_lock);

	smlu_cgroup->core = core;
	smlu_cgroup->minor = ddev->primary;
	mutex_init(&smlu_cgroup->open_lock);
	INIT_LIST_HEAD(&smlu_cgroup->pid_head);
	spin_lock_init(&smlu_cgroup->pid_lock);
	cn_dev_core_info(core, "cdev %u:%u, %s, added",
				smlu_cgroup->minor->major,
				smlu_cgroup->minor->index,
				dev_name(smlu_cgroup->minor->kdev));

	return smlu_cgroup->minor->index;

err_put:
	cnhost_dev_put(ddev);
err_update:
	cn_kfree(smlu_cgroup);
	return ret;
}

/*
 * 1.delete the device node.
 * 2.free the smlu_cgroup, release the quota from total
 * 3.dec the refcount of smlu_cgroup
 */
int cn_smlu_cap_node_exit(struct cn_core_set *core, int minor)
{
	struct cnhost_minor *pminor;
	struct smlu_cgroup *smlu_cgroup;
	struct smlu_set *smlu_set;
	struct smlu_cgroup_subsys *ss;
	int i;

	if (unlikely(!core) || !cn_is_smlu_support(core)) {
		cn_dev_err("core invalid");
		return -EINVAL;
	}

	if (!cn_is_host_ns()) {
		cn_dev_core_err(core, "Denied destory mlu_cap node in docker");
		return -EACCES;
	}

	/*
	 * Notice
	 * we need to check whether smlu_cap node is using, driver-api close mi_cap after open immediately,
	 * so we don't hold the open count, so check by smlu_cgroup->pid_head.
	 * if driver-api change, we should move step 2 to cndrv_smlu_cgroup_drv.release() or just keep here is ok,
	 * cause cnhost_dev_unregister with open count protected.
	 */

	/* step 1. unregister the managed device */
	pminor = find_cnhost_minor(CNHOST_DEV_MINOR_SMLU_CAP, minor);
	if (IS_ERR(pminor)) {
		cn_dev_core_err(core, "can't find minor dev %d", minor);
		return -ENXIO;
	}
	smlu_cgroup = (struct smlu_cgroup *)(pminor->dev->dev_private);

	spin_lock(&smlu_cgroup->pid_lock);
	while (!list_empty(&smlu_cgroup->pid_head)) {
		struct pid_info_s *pid_info_node;

		cn_dev_core_info(core, "Can't destory mlu_cap:%s, waiting for user to close FD, pid info:",
				dev_name(pminor->kdev));
		list_for_each_entry(pid_info_node, &smlu_cgroup->pid_head, smlu_cgrp_pid_node) {
			cn_dev_core_info(core, "tgid:%d active_pid:%d", pid_info_node->tgid,  pid_info_node->active_pid);
		}
		spin_unlock(&smlu_cgroup->pid_lock);
		ssleep(5);
		spin_lock(&smlu_cgroup->pid_lock);
	}
	spin_unlock(&smlu_cgroup->pid_lock);

	cn_dev_core_info(core, "cdev %u:%u, %s, deleted",
				pminor->major,
				pminor->index,
				dev_name(pminor->kdev));
	cnhost_dev_unregister(pminor->dev);/* with open count protected, but driver-api had closed */
	cnhost_dev_put(pminor->dev);

	smlu_set = core->smlu_set;

	/* step 2. maintanence rbtree & list */
	write_lock(&smlu_set->quota_lock);
	/* update quota usage info */
	smlu_for_each_subsys(ss, i) {
		smlu_set->total[i].usage -= smlu_cgroup->resources[i].max;
	}
	write_unlock(&smlu_set->quota_lock);

	write_lock(&smlu_set->cg_lock);
	delete_smlucg_rb_node(&smlu_set->ns_tree, smlu_cgroup);
	write_unlock(&smlu_set->cg_lock);

	spin_lock(&smlu_set->caps_lock);
	list_del(&smlu_cgroup->cap_node);
	spin_unlock(&smlu_set->caps_lock);

	cn_kfree(smlu_cgroup);

	return 0;
}
