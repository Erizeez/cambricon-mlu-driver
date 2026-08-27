#include "cndrv_core.h"
#include "cndrv_bus.h"
#include "cndrv_debug.h"
#include "cndrv_ioctl.h"
#include "exp_mgnt_private.h"

static int check_580(struct cn_core_set *core, unsigned int index)
{
	return 1;
}

struct cndump_reg_map mlu580_regmap[] = {
	{"PCIE GIC:", 0x5040, 0x5080, 0, NULL},
	{"PCIE Counter:", 0x580a0, 0x58174, 0, check_580},
	{"CPU:", 0x800180, 0x8001b0, 0, NULL},
	{"CPU:", 0x800104, 0x800108, 0, NULL},
	{"CPU:", 0x8001E0, 0x800210, 0, NULL},
	{"CPU:", 0x800360, 0x8003fc, 0, NULL},
	{"CPU:", 0x800240, 0x80024c, 0, NULL}
};

