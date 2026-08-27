#include "cndrv_core.h"
#include "cndrv_bus.h"
#include "cndrv_debug.h"
#include "cndrv_ioctl.h"
#include "exp_mgnt_private.h"

static int check_590(struct cn_core_set *core, unsigned int index)
{
	return 1;
}

struct cndump_reg_map mlu590_regmap[] = {
	{"PCIE GIC:", 0x5040, 0x5080, 0, NULL},
	{"PCIE Counter:", 0x580a0, 0x58174, 0, check_590},
	{"TOP south2:", 0x948100, 0x948104, 0, NULL},
	{"TOP south1:", 0x947100, 0x947104, 0, NULL},
	{"TOP south1:", 0x947018, 0x94701c, 0, NULL},
	{"TOP south0:", 0x946100, 0x946104, 0, NULL},
	{"TOP west2:", 0x945100, 0x945104, 0, NULL},
	{"TOP west1:", 0x944124, 0x944128, 0, NULL},
	{"TOP west0:", 0x943124, 0x943128, 0, NULL},
	{"TOP east2:", 0x942120, 0x942124, 0, NULL},
	{"TOP east1:", 0x941124, 0x941128, 0, NULL},
	{"TOP east0:", 0x940124, 0x940128, 0, NULL},
	{"TOP south csr:", 0x19840b0, 0x19840c8, 0, NULL},
	{"PCIE slave bridge:", 0x19db130, 0x19db138, 0, NULL},
	{"PCIE slave bridge:", 0x19da130, 0x19da138, 0, NULL},
	{"CPU:", 0x800180, 0x8001b0, 0, NULL},
	{"CPU:", 0x800104, 0x800108, 0, NULL},
	{"CPU:", 0x8001E0, 0x800210, 0, NULL},
	{"CPU:", 0x800360, 0x8003fc, 0, NULL},
	{"CPU:", 0x800240, 0x80024c, 0, NULL}
};


