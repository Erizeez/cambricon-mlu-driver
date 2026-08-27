#ifndef __SMLU_V2_H__
#define __SMLU_V2_H__

#include "cndrv_debug.h"
#include "cndrv_smlu.h"

#include "smlu_cgroup.h"
#include "smlu_rbtree.h"


#define SUBSYS(_x) extern struct smlu_cgroup_subsys _x ## _cgrp_subsys;
SMLU_CGROUP_LIST
#undef SUBSYS

extern struct smlu_cgroup_subsys *smlu_cgroup_subsys[];

/**
 * smlu_for_each_subsys - iterate all enabled cgroup subsystems
 * @ss: the iteration cursor
 * @ssid: the index of @ss, SMLU_CGROUP_SUBSYS_COUNT after reaching the end
 */
#define smlu_for_each_subsys(ss, ssid)					\
	for ((ssid) = 0; (ssid) < SMLU_CGROUP_SUBSYS_COUNT &&		\
	     (((ss) = smlu_cgroup_subsys[ssid]) || true); (ssid)++)



/* cgroup callback */
struct smlu_cgroup_subsys {
	int (*css_init)(struct cn_core_set *core);
	int (*css_online)(struct cn_core_set *core);
	int (*css_offline)(struct cn_core_set *core);/* set to max */
	int (*css_try_charge)(struct cn_core_set *core, void *fp, __u64 usage);
	void (*css_uncharge)(struct cn_core_set *core, void *fp, __u64 usage);
	int (*css_exit)(struct cn_core_set *core);
};

struct smlu_set {
	struct cn_core_set *core;
	struct rb_root ns_tree;/* protect by cg_lock */
	rwlock_t cg_lock;
	struct list_head caps_head;/* protect by caps_lock, commit to ns_tree when opened */
	spinlock_t caps_lock;
	rwlock_t quota_lock;
	/* new add cgroup must < (total.max - total.usage), protect by quota_lock */
	struct smlu_cgroup_res total[SMLU_CGROUP_SUBSYS_COUNT];/* quota info */
};

#endif // __SMLU_V2_H__