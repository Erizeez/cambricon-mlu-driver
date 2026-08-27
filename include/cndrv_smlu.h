#ifndef __CNDRV_SMLU_H__
#define __CNDRV_SMLU_H__

#include "cndrv_core.h"
#include "cndrv_monitor_usr.h"//struct cndev_smlu_cgroup_info


#define SMLU_MAX_OVERCOMMIT_FACTOR (50)

/* the new add should follow struct cndev_smlu_cgroup_res */
#define SMLU_CGROUP_LIST \
			SUBSYS(mem) \
			SUBSYS(ipu)

/* define the enumeration of all cgroup subsystems */
#define SUBSYS(_x) _x ## _cgrp_id,
enum smlu_cgroup_subsys_id {
	SMLU_CGROUP_LIST
	SMLU_CGROUP_SUBSYS_COUNT,
};
#undef SUBSYS

/* need to split to different resource types? */
struct smlu_cgroup_res {
	__u32 factor;/* (0 - 100) percentage for overcommit, "no float in kernel" rule */
	__u64 max;/* limited max */
	__u64 usage;/* current usage, for device memory it's bytes; for xPU, it's a bitmask */
};

#ifdef CONFIG_CNDRV_SMLU

/**
 * cn_smlu_cap_node_init(), per-instance. called while cnmon create smlu instance.
 *     smlu-cap node provide interface for smlu to add control group(s),
 *     a control group is a policy for resource(device memory, ipu, etc).
 */
int cn_smlu_cap_node_init(struct cn_core_set *core, struct cndev_smlu_cgroup_info *res);

/**
 * cn_smlu_cap_node_exit(), called while cnmon destroy smlu instance.
 *
 */
int cn_smlu_cap_node_exit(struct cn_core_set *core, int minor);

int cn_smlu_late_init(struct cn_core_set *core);

void cn_smlu_late_exit(struct cn_core_set *core);

int cn_smlu_private_data_init(struct fp_priv_data *fp_private_data);

int cn_smlu_private_data_exit(struct fp_priv_data *fp_private_data);

int cn_smlu_try_charge(struct cn_core_set *core, enum smlu_cgroup_subsys_id subsys,
						void *fp, __u64 usage);

void cn_smlu_uncharge(struct cn_core_set *core, enum smlu_cgroup_subsys_id subsys,
						void *fp, __u64 usage);

/* quota & usage info */
int cn_smlu_query_name_space(struct cn_core_set *core, enum smlu_cgroup_subsys_id subsys,
			void *active_ns, struct smlu_cgroup_res *res);

/* pid usage info */
int cn_smlu_query_name_space_pid_info(struct cn_core_set *core, enum smlu_cgroup_subsys_id subsys,
			struct pid_info_s *pid_info);

/* pid usage info */
int cn_smlu_query_name_space_pid_infos(struct cn_core_set *core, enum smlu_cgroup_subsys_id subsys,
			int *num, struct proc_mem_info *mem_info);

/* quota & usage info */
int cn_smlu_query_instance(struct cn_core_set *core, struct cndev_smlu_cgroup_info *cgroup_info);

/* quota & usage info */
int cn_smlu_query_all_instances(struct cn_core_set *core, int *num, struct cndev_smlu_cgroup_info *cgroup_info);

int cn_core_set_smlu_mode(struct cn_core_set *core, int enable);

int cn_is_smlu_en(struct cn_core_set *core);

int cn_is_smlu_support(struct cn_core_set *core);

int cn_smlu_cap_show(struct seq_file *m, void *v);
#else
static inline int cn_smlu_cap_node_init(struct cn_core_set *core, struct cndev_smlu_cgroup_info *res)
{
	return -EOPNOTSUPP;
}

static inline int cn_smlu_cap_node_exit(struct cn_core_set *core, int minor)
{
	return -EOPNOTSUPP;
}

static inline int cn_smlu_late_init(struct cn_core_set *core)
{
	return 0;
}

static inline void cn_smlu_late_exit(struct cn_core_set *core)
{
}

static inline int cn_smlu_private_data_init(struct fp_priv_data *fp_private_data)
{
	return 0;
}

static inline int cn_smlu_private_data_exit(struct fp_priv_data *fp_private_data)
{
	return 0;
}

static inline int cn_smlu_try_charge(struct cn_core_set *core, enum smlu_cgroup_subsys_id subsys,
						void *fp, __u64 usage)
{
	return 0;/* not split */
}

static inline void cn_smlu_uncharge(struct cn_core_set *core, enum smlu_cgroup_subsys_id subsys,
						void *fp, __u64 usage)
{
}

static inline int cn_smlu_query_name_space(struct cn_core_set *core, enum smlu_cgroup_subsys_id subsys,
			void *active_ns, struct smlu_cgroup_res *res)
{
	return -EOPNOTSUPP;
}

static inline int cn_smlu_query_name_space_pid_info(struct cn_core_set *core, enum smlu_cgroup_subsys_id subsys,
			struct pid_info_s *pid_info)
{
	return -EOPNOTSUPP;
}

static inline int cn_smlu_query_name_space_pid_infos(struct cn_core_set *core, enum smlu_cgroup_subsys_id subsys,
			int *num, struct proc_mem_info *mem_info)
{
	return -EOPNOTSUPP;
}

static inline int cn_smlu_query_instance(struct cn_core_set *core, struct cndev_smlu_cgroup_info *cgroup_info)
{
	return -EOPNOTSUPP;
}

static inline int cn_smlu_query_all_instances(struct cn_core_set *core,
			int *num, struct cndev_smlu_cgroup_info *cgroup_info)
{
	return -EOPNOTSUPP;
}

static inline int cn_core_set_smlu_mode(struct cn_core_set *core, int enable)
{
	return -EOPNOTSUPP;
}

static inline int cn_is_smlu_en(struct cn_core_set *core)
{
	return 0;
}

static inline int cn_is_smlu_support(struct cn_core_set *core)
{
	return 0;
}

static inline int cn_smlu_cap_show(struct seq_file *m, void *v)
{
	return -EOPNOTSUPP;
}
#endif /* CONFIG_CNDRV_SMLU */

#endif // __CNDRV_SMLU_H__