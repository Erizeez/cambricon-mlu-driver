#include <linux/version.h>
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
#include <linux/seq_file.h>

#include "cndrv_cndev.h"//cndev_card_memory_info()
#include "smlu_internal.h"

/* generate an array of cgroup subsystem pointers */
#define SUBSYS(_x) [_x ## _cgrp_id] = &_x ## _cgrp_subsys,
struct smlu_cgroup_subsys *smlu_cgroup_subsys[] = {
	SMLU_CGROUP_LIST
};
#undef SUBSYS

/* array of cgroup subsystem names */
#define SUBSYS(_x) [_x ## _cgrp_id] = #_x,
static const char *smlu_cgroup_subsys_name[] = {
	SMLU_CGROUP_LIST
};
#undef SUBSYS

/* insert_smlucg_rb_node */
//INSERT_RB_NODE_OPS(smlu_cgroup, active_ns, smlucg);
/* delete_smlucg_rb_node */
DELETE_RB_NODE_OPS(smlu_cgroup, smlucg);
/* search_smlucg_rb_node */
SEARCH_RB_NODE_OPS(smlu_cgroup, active_ns, smlucg);

/* MONITOR_CNDEV_SET_FEATURE, CNHOST_DEV_ROOT_ONLY */
int cn_core_set_smlu_mode(struct cn_core_set *core, int enable)
{
	struct smlu_cgroup_subsys *ss;
	int i;
	int ret;

	if (!cn_is_smlu_support(core))
		return -EINVAL;

	if (core->smlu_enable == enable) {
		return 0;
	}

	if (core->open_count) {
		cn_dev_core_err(core, "This card is busy");
		return -EBUSY;
	}

	if (enable) {
		smlu_for_each_subsys(ss, i) {
			if (ss->css_online) {
				ret = ss->css_online(core);
				if (ret) {
					cn_dev_core_err(core, "[%s] css_online fail", smlu_cgroup_subsys_name[i]);
					return ret;
				}
			}
		}
	} else {
		smlu_for_each_subsys(ss, i) {
			if (ss->css_offline) {
				ret = ss->css_offline(core);
				if (ret) {
					cn_dev_core_err(core, "[%s] css_offline fail", smlu_cgroup_subsys_name[i]);
					return ret;
				}
			}
		}
	}

	core->smlu_enable = enable;
	return 0;
}

int cn_is_smlu_en(struct cn_core_set *core)
{
	return core->smlu_enable;
}

int cn_is_smlu_support(struct cn_core_set *core)
{
	if (IS_ERR_OR_NULL(core))
		return 0;

	if (cn_core_is_vf(core)) {
		return 0;
	}

	if (isEdgePlatform(core)) {
		return 0;
	}

	if (MLUID_MAJOR_ID(core->device_id) >= 3)
		return 1;

	return 0;
}

int cn_smlu_late_init(struct cn_core_set *core)
{
	struct smlu_set *smlu_set;
	struct smlu_cgroup_subsys *ss;
	int i;
	int ret;

	/* to save EDGE os mem */
	if (!cn_is_smlu_support(core))
		return 0;

	cn_dev_core_info(core, "namespace:(%px:%px)", task_active_pid_ns(current), &init_pid_ns);

	smlu_set = cn_kzalloc(sizeof(struct smlu_set), GFP_KERNEL);
	if (smlu_set == NULL) {
		cn_dev_core_err(core, "alloc smlu_set fail");
		return -ENOMEM;
	}

	core->smlu_set = smlu_set;
	smlu_set->core = core;
	rwlock_init(&smlu_set->cg_lock);/* lock used for rbtree insert/delete */
	rwlock_init(&smlu_set->quota_lock);/* lock used for update total */
	spin_lock_init(&smlu_set->caps_lock);/* lock used for caps ops */
	INIT_LIST_HEAD(&smlu_set->caps_head);

	smlu_for_each_subsys(ss, i) {
		if (ss->css_init) {
			ret = ss->css_init(core);
			if (ret) {
				cn_dev_core_err(core, "[%s] css_init fail", smlu_cgroup_subsys_name[i]);
				return ret;
			}
		}

		switch (i) {
		case mem_cgrp_id: {
			struct cndev_memory_info info;

			memset(&info, 0x0, sizeof(struct cndev_memory_info));
			ret = cndev_card_memory_info(core, &info);
			if (ret) {
				cn_dev_core_err(core, "smlu: cndev_card_memory_info error:%d", ret);
				return ret;
			}
			smlu_set->total[i].max = info.phy_total << 20;//core->board_info.total_memory;
			smlu_set->total[i].usage = 0;
			smlu_set->total[i].factor = SMLU_MAX_OVERCOMMIT_FACTOR;
			break;
		}
		case ipu_cgrp_id:
			smlu_set->total[i].max = 100;//ipu util
			smlu_set->total[i].usage = 0;
			smlu_set->total[i].factor = SMLU_MAX_OVERCOMMIT_FACTOR;
			break;
		default:
			cn_dev_core_err(core, "unknown smlu cgroup subsystem");
			break;
		}
	}
	return 0;
}

void cn_smlu_late_exit(struct cn_core_set *core)
{
	struct smlu_set *smlu_set;
	struct smlu_cgroup *smlu_cgroup, *tmp;
	struct smlu_cgroup_subsys *ss;
	int i;
	int ret;

	if (!cn_is_smlu_support(core))
		return;
	
	smlu_set = core->smlu_set;

	/* if cnmon do not destroy smlu instances, cleanup here. */
	spin_lock(&smlu_set->caps_lock);
	list_for_each_entry_safe(smlu_cgroup, tmp, &smlu_set->caps_head, cap_node) {
		list_del(&smlu_cgroup->cap_node);
		if (smlu_cgroup->minor) {
			cn_dev_core_info(core, "cdev %u:%u, %s, deleted",
				smlu_cgroup->minor->major,
				smlu_cgroup->minor->index,
				dev_name(smlu_cgroup->minor->kdev));
			cnhost_dev_unregister(smlu_cgroup->minor->dev);
			cnhost_dev_put(smlu_cgroup->minor->dev);
		}

		write_lock(&smlu_set->cg_lock);
		/* update quota usage info */
		smlu_for_each_subsys(ss, i) {
			smlu_set->total[i].usage -= smlu_cgroup->resources[i].max;
		}
		/* maintanence rbtree */
		delete_smlucg_rb_node(&smlu_set->ns_tree, smlu_cgroup);
		write_unlock(&smlu_set->cg_lock);

		cn_kfree(smlu_cgroup);
	}
	spin_unlock(&smlu_set->caps_lock);

	smlu_for_each_subsys(ss, i) {
		if (ss->css_exit) {
			ret = ss->css_exit(core);
			if (ret) {
				cn_dev_core_err(core, "[%s] css_exit fail", smlu_cgroup_subsys_name[i]);
				return;
			}
		}
	}

	cn_kfree(core->smlu_set);
}

/* smlu couldn't be enable/disable during devnode open */
int cn_smlu_private_data_init(struct fp_priv_data *priv_data)
{
	struct pid_info_s *pid_info_node = priv_data->pid_info_node;
	struct cn_core_set *core = priv_data->core;
	struct smlu_set *smlu_set = core->smlu_set;
	struct smlu_cgroup *smlu_cgroup;

	if (!cn_is_smlu_en(core))
		return 0;

	read_lock(&smlu_set->cg_lock);
	smlu_cgroup = search_smlucg_rb_node(&smlu_set->ns_tree, task_active_pid_ns(current));
	if (!smlu_cgroup) {
		cn_dev_core_err(core, "need create smlu instances and open /dev/cambricon-caps/dev%d_miX first",
			core->pf_idx);
		read_unlock(&smlu_set->cg_lock);
		return -ESRCH;
	}
	/* TODO smlu_cgroup use individual struct pid_info_s, kzalloc priv_data->smlu_priv_data */
	spin_lock(&smlu_cgroup->pid_lock);
	list_add_tail(&pid_info_node->smlu_cgrp_pid_node, &smlu_cgroup->pid_head);
	spin_unlock(&smlu_cgroup->pid_lock);
	read_unlock(&smlu_set->cg_lock);

	return 0;
}

/* smlu couldn't be enable/disable during devnode open */
int cn_smlu_private_data_exit(struct fp_priv_data *priv_data)
{
	struct pid_info_s *pid_info_node = priv_data->pid_info_node;
	struct cn_core_set *core = priv_data->core;
	struct smlu_set *smlu_set = core->smlu_set;
	struct smlu_cgroup *smlu_cgroup;

	if (!cn_is_smlu_en(core))
		return 0;

	read_lock(&smlu_set->cg_lock);
	smlu_cgroup = search_smlucg_rb_node(&smlu_set->ns_tree, task_active_pid_ns(current));
	if (!smlu_cgroup) {
		cn_dev_core_err(core, "weird, can't find smlu_cgroup of namespace:%px", task_active_pid_ns(current));
		read_unlock(&smlu_set->cg_lock);
		return -ESRCH;
	}
	/* TODO smlu_cgroup use individual struct pid_info_s, kfree priv_data->smlu_priv_data */
	spin_lock(&smlu_cgroup->pid_lock);
	list_del(&pid_info_node->smlu_cgrp_pid_node);
	spin_unlock(&smlu_cgroup->pid_lock);
	read_unlock(&smlu_set->cg_lock);

	return 0;
}


int cn_smlu_try_charge(struct cn_core_set *core, enum smlu_cgroup_subsys_id subsys,
			void *fp, __u64 usage)
{
	struct smlu_cgroup_subsys *ss = smlu_cgroup_subsys[subsys];
	int ret = 0;

	if (!cn_is_smlu_en(core))
		return 0;

	if (ss->css_try_charge) {
		ret = ss->css_try_charge(core, fp, usage);
		if (ret) {
			cn_dev_core_debug(core, "[%s] css_try_charge fail", smlu_cgroup_subsys_name[subsys]);
		}
	}
	return ret;
}

void cn_smlu_uncharge(struct cn_core_set *core, enum smlu_cgroup_subsys_id subsys,
			void *fp, __u64 usage)
{
	struct smlu_cgroup_subsys *ss = smlu_cgroup_subsys[subsys];

	if (!cn_is_smlu_en(core))
		return;

	if (ss->css_uncharge) {
		ss->css_uncharge(core, fp, usage);
	}
}

/* query subsys's quota and usage info of a namespace */
int cn_smlu_query_name_space(struct cn_core_set *core, enum smlu_cgroup_subsys_id subsys,
			void *active_ns, struct smlu_cgroup_res *res)
{
	struct smlu_set *smlu_set;
	struct smlu_cgroup *smlu_cgroup;
	int ret = 0;

	if (!cn_is_smlu_en(core))
		return -EINVAL;

	smlu_set = core->smlu_set;

	read_lock(&smlu_set->cg_lock);
	smlu_cgroup = search_smlucg_rb_node(&smlu_set->ns_tree, active_ns ? active_ns : task_active_pid_ns(current));
	if (!smlu_cgroup) {
		cn_dev_core_debug(core, "can't find smlu_cgroup of active_ns:%px", active_ns);
		ret = -ESRCH;
		goto out;
	}
	memcpy(res, &smlu_cgroup->resources[subsys], sizeof(struct smlu_cgroup_res));
out:
	read_unlock(&smlu_set->cg_lock);
	return ret;
}

/*
 * query subsys's pid info of a namespace
 * @param [in,out] pid_info, in with active_ns & tgid, out filled with usedsize
 */
int cn_smlu_query_name_space_pid_info(struct cn_core_set *core, enum smlu_cgroup_subsys_id subsys,
			struct pid_info_s *pid_info)
{
	struct smlu_set *smlu_set;
	struct smlu_cgroup *smlu_cgroup;
	struct pid_info_s *pid_info_node;
	int ret = 0;

	if (!cn_is_smlu_en(core))
		return -EINVAL;

	/* TODO ipu util */
	if (subsys != mem_cgrp_id)
		return -EINVAL;

	smlu_set = core->smlu_set;

	read_lock(&smlu_set->cg_lock);
	smlu_cgroup = search_smlucg_rb_node(&smlu_set->ns_tree, pid_info->active_ns);
	if (!smlu_cgroup) {
		cn_dev_core_err(core, "can't find smlu_cgroup of active_ns:%px", pid_info->active_ns);
		ret = -ESRCH;
		goto out;
	}
	ret = -ESRCH;// not found
	spin_lock(&smlu_cgroup->pid_lock);
	list_for_each_entry(pid_info_node, &smlu_cgroup->pid_head, smlu_cgrp_pid_node) {
		if (pid_info_node->active_pid == pid_info->active_pid) {
			pid_info->phy_usedsize = pid_info_node->phy_usedsize;
			pid_info->vir_usedsize = pid_info_node->vir_usedsize;
			ret = 0;
			break;
		}
	}
	spin_unlock(&smlu_cgroup->pid_lock);
out:
	read_unlock(&smlu_set->cg_lock);
	return ret;
}

/* num will be update to the real get item number */
int cn_smlu_query_name_space_pid_infos(struct cn_core_set *core, enum smlu_cgroup_subsys_id subsys,
			int *num, struct proc_mem_info *mem_info)
{
	struct smlu_set *smlu_set;
	struct pid_info_s *pid_info_node;
	int i = 0;
	int ret = 0;

	if (!cn_is_smlu_en(core))
		return -EINVAL;

	/* TODO ipu util */
	if (subsys != mem_cgrp_id)
		return -EINVAL;

	if (!num || *num <= 0)
		return -EINVAL;

	smlu_set = core->smlu_set;

	read_lock(&smlu_set->cg_lock);
	if (!cn_is_host_ns()) {
		struct smlu_cgroup *smlu_cgroup;

		smlu_cgroup = search_smlucg_rb_node(&smlu_set->ns_tree, task_active_pid_ns(current));
		if (!smlu_cgroup) {
			cn_dev_core_err(core, "can't find smlu_cgroup of current_ns:%px", task_active_pid_ns(current));
			read_unlock(&smlu_set->cg_lock);
			return -ESRCH;
		}
		spin_lock(&smlu_cgroup->pid_lock);
		if (list_empty(&smlu_cgroup->pid_head)) {
			spin_unlock(&smlu_cgroup->pid_lock);
			goto out;
		}
		list_for_each_entry(pid_info_node, &smlu_cgroup->pid_head, smlu_cgrp_pid_node) {
			mem_info[i].pid = pid_info_node->active_pid;
			mem_info[i].phy_memused = pid_info_node->phy_usedsize;
			mem_info[i].virt_memused = pid_info_node->vir_usedsize;
			i++;
			if (i >= *num)
				break;
		}
		spin_unlock(&smlu_cgroup->pid_lock);
		*num = i;
	} else {
		/* pf can see all pids, or just return fail to go the old way */
		tree_traverse_and_operate(smlu_set->ns_tree, smlu_cgroup, {
			spin_lock(&post->pid_lock);
			list_for_each_entry(pid_info_node, &post->pid_head, smlu_cgrp_pid_node) {
				mem_info[i].pid = pid_info_node->active_pid;
				mem_info[i].phy_memused = pid_info_node->phy_usedsize;
				mem_info[i].virt_memused = pid_info_node->vir_usedsize;
				i++;
				if (i >= *num) {
					spin_unlock(&post->pid_lock);
					goto enough;
				}
			}
			spin_unlock(&post->pid_lock);
		});
enough:
		*num = i;
	}
out:
	read_unlock(&smlu_set->cg_lock);
	return ret;
}

/* query one smlu cap's quota and usage info by instance id */
int cn_smlu_query_instance(struct cn_core_set *core, struct cndev_smlu_cgroup_info *cgroup_info)
{
	struct smlu_set *smlu_set;
	struct smlu_cgroup *smlu_cgroup;
	struct smlu_cgroup_subsys *ss;
	int cgrp_id = cgroup_info->cgrp_id;
	int subsys;
	int ret = -ENXIO;

	if (!cn_is_smlu_support(core))
		return -EINVAL;

	smlu_set = core->smlu_set;

	spin_lock(&smlu_set->caps_lock);
	list_for_each_entry(smlu_cgroup, &smlu_set->caps_head, cap_node) {
		cn_dev_core_debug(core, "iter smlu cap node %u:%u, %s",
				smlu_cgroup->minor->major,
				smlu_cgroup->minor->index,
				dev_name(smlu_cgroup->minor->kdev));
		if (smlu_cgroup->minor->index == cgrp_id) {
			/* had binded other namespace */
			if (smlu_cgroup->active_ns && (smlu_cgroup->active_ns != task_active_pid_ns(current))) {
				if (!cn_is_host_ns()) {
					ret = -EPERM;
					break;
				}
			}
			//TODO
			// cgroup_info->bus = mi_info->bus_num;
			// cgroup_info->device = (mi_info->devfn >> 3) & 0x1f;
			// cgroup_info->function = mi_info->devfn & 0x7;
			// memcpy(cgroup_info->uuid, brdinfo_rmt.uuid, DRIVER_PMU_UUID_SIZE);

			smlu_for_each_subsys(ss, subsys) {
				cn_dev_core_debug(core, "found cgrp_id[%d] subsys[%d]:%s quota = 0x%llx, usage = 0x%llx,"
					"overcommit factor = %d, bind to namespace:%px",
					cgrp_id, subsys, smlu_cgroup_subsys_name[subsys],
					smlu_cgroup->resources[subsys].max, smlu_cgroup->resources[subsys].usage,
					smlu_cgroup->resources[subsys].factor, smlu_cgroup->active_ns);

				cgroup_info->factor = smlu_cgroup->resources[subsys].factor;
				cgroup_info->cgroup_item[subsys][SMLU_MAX] = smlu_cgroup->resources[subsys].max;
				cgroup_info->cgroup_item[subsys][SMLU_USAGE] = smlu_cgroup->resources[subsys].usage;
			}
			ret = 0;
			break;
		}
	}
	spin_unlock(&smlu_set->caps_lock);
	return ret;
}

/* query numbers of smlu caps' quota and usage info, num will be update to real get number if > total caps */
int cn_smlu_query_all_instances(struct cn_core_set *core, int *num, struct cndev_smlu_cgroup_info *cgroup_info)
{
	struct smlu_set *smlu_set;
	struct smlu_cgroup *smlu_cgroup;
	struct cndev_smlu_cgroup_info *iter;
	int i = 0;
	struct smlu_cgroup_subsys *ss;
	int subsys;
	int ret = -1;

	if (!cn_is_smlu_support(core))
		return -EINVAL;

	if (!num || *num <= 0)
		return -EINVAL;

	smlu_set = core->smlu_set;

	spin_lock(&smlu_set->caps_lock);
	list_for_each_entry(smlu_cgroup, &smlu_set->caps_head, cap_node) {
		cn_dev_core_debug(core, "iter smlu cap node %u:%u, %s",
				smlu_cgroup->minor->major,
				smlu_cgroup->minor->index,
				dev_name(smlu_cgroup->minor->kdev));
		
		if (smlu_cgroup->active_ns != task_active_pid_ns(current)) {
			/* only return the matched namespace's cap info*/
			if (!cn_is_host_ns())
				continue;
			else {
				/* init_pid_ns can see all instances. */
			}
		}

		iter = &cgroup_info[i];
		//TODO
		// iter->bus = mi_info->bus_num;
		// iter->device = (mi_info->devfn >> 3) & 0x1f;
		// iter->function = mi_info->devfn & 0x7;
		// memcpy(iter->uuid, brdinfo_rmt.uuid, DRIVER_PMU_UUID_SIZE);
		smlu_for_each_subsys(ss, subsys) {
			cn_dev_core_debug(core, "subsys[%d]:%s quota = 0x%llx, usage = 0x%llx,"
				"overcommit factor = %d, bind to namespace:%px",
				subsys, smlu_cgroup_subsys_name[subsys],
				smlu_cgroup->resources[subsys].max, smlu_cgroup->resources[subsys].usage,
				smlu_cgroup->resources[subsys].factor, smlu_cgroup->active_ns);

			iter->factor = smlu_cgroup->resources[subsys].factor;
			iter->cgroup_item[i][SMLU_MAX] = smlu_cgroup->resources[subsys].max;
			iter->cgroup_item[i][SMLU_USAGE] = smlu_cgroup->resources[subsys].usage;
		}
		iter->cgrp_id = smlu_cgroup->minor->index;
		i++;
		if (i >= *num)
			break;
	}
	*num = i;//update the real item number
	ret = 0;
	spin_unlock(&smlu_set->caps_lock);
	
	return ret;
}

int cn_smlu_cap_show(struct seq_file *m, void *v)
{
	struct cn_core_set *core = (struct cn_core_set *)m->private;
	struct smlu_set *smlu_set = core->smlu_set;
	struct smlu_cgroup *smlu_cgroup;
	struct smlu_cgroup_subsys *ss;
	int i;

	if (!cn_is_smlu_support(core))
		return -EINVAL;

	smlu_set = core->smlu_set;

	seq_printf(m, "smlu_support:%d smlu_enable:%d\n", cn_is_smlu_support(core), cn_is_smlu_en(core));
	read_lock(&smlu_set->quota_lock);
	smlu_for_each_subsys(ss, i) {
		seq_printf(m, "subsys[%d]:%s total = %lld, usage = %lld, overcommit factor = %d\n",
			i, smlu_cgroup_subsys_name[i],
			smlu_set->total[i].max, smlu_set->total[i].usage, smlu_set->total[i].factor);
	}
	read_unlock(&smlu_set->quota_lock);

	seq_puts(m, "-------------------------\nlist traverse\n");
	spin_lock(&smlu_set->caps_lock);
	list_for_each_entry(smlu_cgroup, &smlu_set->caps_head, cap_node) {
		if (smlu_cgroup->minor) {
			seq_printf(m, "--smlu cap node %u:%u, %s\n",
				smlu_cgroup->minor->major,
				smlu_cgroup->minor->index,
				dev_name(smlu_cgroup->minor->kdev));
		}
		smlu_for_each_subsys(ss, i) {
			seq_printf(m, "----subsys[%d]:%s quota = %lld, usage = %lld,"
				"overcommit factor = %d, bind to namespace:%px\n",
				i, smlu_cgroup_subsys_name[i],
				smlu_cgroup->resources[i].max, smlu_cgroup->resources[i].usage,
				smlu_cgroup->resources[i].factor, smlu_cgroup->active_ns);
		}
		
	}
	spin_unlock(&smlu_set->caps_lock);

	seq_puts(m, "-------------------------\nnamespace rbtree traverse\n");
	read_lock(&smlu_set->cg_lock);
	tree_traverse_and_operate(smlu_set->ns_tree, smlu_cgroup, {
		struct pid_info_s *pid_info_node;

		seq_printf(m, "smlu_cgroup:%px\n", post);
		smlu_for_each_subsys(ss, i) {
			seq_printf(m, "----subsys[%d]:%s quota = 0x%llx, usage = 0x%llx,"
			"overcommit factor = %d, bind to namespace:%px\n",
				i, smlu_cgroup_subsys_name[i],
				post->resources[i].max, post->resources[i].usage,
				post->resources[i].factor, post->active_ns);
		}
		spin_lock(&post->pid_lock);
		list_for_each_entry(pid_info_node, &post->pid_head, smlu_cgrp_pid_node) {
			cn_dev_core_info(core, "tgid:%d active_pid:%d, mem used:0x%llx",
				pid_info_node->tgid,  pid_info_node->active_pid, pid_info_node->phy_usedsize);
		}
		spin_unlock(&post->pid_lock);
	});
	read_unlock(&smlu_set->cg_lock);
	return 0;
}
