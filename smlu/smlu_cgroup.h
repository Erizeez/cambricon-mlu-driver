#ifndef __SMLU_CGROUP_H__
#define __SMLU_CGROUP_H__

#include "cndrv_smlu.h"

struct smlu_cgroup {
	struct cnhost_minor *minor;
	struct list_head cap_node;
	struct rb_node ns_node;
	struct cn_core_set *core;
	struct list_head pid_head;
	spinlock_t pid_lock;
	struct pid_namespace *active_ns; /* key of rbtree, needed to indicate this cap node is occupied, updated when opened */
	struct mutex open_lock;/* protect concurrency smlu_cap_open() to bind active_ns */
	struct smlu_cgroup_res resources[SMLU_CGROUP_SUBSYS_COUNT];
};

#endif // __SMLU_CGROUP_H__