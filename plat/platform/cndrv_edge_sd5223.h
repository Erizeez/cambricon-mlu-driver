#ifndef __CNDRV_EDGE_SD5223_H_
#define __CNDRV_EDGE_SD5223_H_

#if defined(CONFIG_CNDRV_SD5223_SOC)
int sd5223_edge_init(struct cn_edge_set *soc_set);
void sd5223_edge_exit(struct cn_edge_set *soc_set);
int sd5223_edge_switch_core_type(void *priv, __u32 policy);
#else
static inline int sd5223_edge_init(struct cn_edge_set *edge_set)
{
	return 0;
}
static inline void sd5223_edge_exit(struct cn_edge_set *edge_set)
{
}
static inline int sd5223_edge_switch_core_type(void *priv, __u32 policy)
{
	return 0;
}
#endif

#endif
