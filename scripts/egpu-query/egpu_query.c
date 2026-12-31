/*
 * Read-only query: asks the loaded NVIDIA RM whether it classifies each GPU as an
 * external GPU (NV2080_CTRL_GPU_INFO_INDEX_SURPRISE_REMOVAL_POSSIBLE reads
 * PDB_PROP_GPU_IS_EXTERNAL_GPU, which stock sets only from the GSP eGPU-bridge check).
 * Uses only RM allocs of client/device/subdevice and GET_INFO controls; frees everything.
 */
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include "nvtypes.h"
#include "nvos.h"
#include "nv_escape.h"
#include "nv-ioctl.h"
#include "nv-ioctl-numbers.h"
#include "class/cl0000.h"
#include "class/cl0080.h"
#include "class/cl2080.h"
#include "ctrl/ctrl0000/ctrl0000gpu.h"
#include "ctrl/ctrl2080/ctrl2080gpu.h"

#define IOC(nr, t) _IOWR(NV_IOCTL_MAGIC, (nr), t)

static int rm_alloc(int fd, NvHandle root, NvHandle parent, NvHandle obj, NvU32 cls, void *p, NvU32 sz)
{
    NVOS21_PARAMETERS a = { .hRoot = root, .hObjectParent = parent, .hObjectNew = obj,
                            .hClass = cls, .pAllocParms = (NvP64)(uintptr_t)p, .paramsSize = sz };
    if (ioctl(fd, IOC(NV_ESC_RM_ALLOC, NVOS21_PARAMETERS), &a) < 0) return -1;
    return a.status;
}
static int rm_ctrl(int fd, NvHandle c, NvHandle o, NvU32 cmd, void *p, NvU32 sz)
{
    NVOS54_PARAMETERS a = { .hClient = c, .hObject = o, .cmd = cmd,
                            .params = (NvP64)(uintptr_t)p, .paramsSize = sz };
    if (ioctl(fd, IOC(NV_ESC_RM_CONTROL, NVOS54_PARAMETERS), &a) < 0) return -1;
    return a.status;
}
static void rm_free(int fd, NvHandle c, NvHandle parent, NvHandle o)
{
    NVOS00_PARAMETERS a = { .hRoot = c, .hObjectParent = parent, .hObjectOld = o };
    ioctl(fd, IOC(NV_ESC_RM_FREE, NVOS00_PARAMETERS), &a);
}

int main(void)
{
    int ctl = open("/dev/nvidiactl", O_RDWR);
    if (ctl < 0) { perror("nvidiactl"); return 1; }
    nv_ioctl_rm_api_version_t v = { .cmd = NV_RM_API_VERSION_CMD_QUERY };
    ioctl(ctl, IOC(NV_ESC_CHECK_VERSION_STR, nv_ioctl_rm_api_version_t), &v);

    NvHandle client = 0;
    NVOS21_PARAMETERS a = { .hClass = NV01_ROOT_CLIENT };
    if (ioctl(ctl, IOC(NV_ESC_RM_ALLOC, NVOS21_PARAMETERS), &a) < 0 || a.status) {
        fprintf(stderr, "root client alloc failed status=0x%x\n", a.status); return 1;
    }
    client = a.hObjectNew;

    NV0000_CTRL_GPU_GET_ATTACHED_IDS_PARAMS ids = {0};
    int st = rm_ctrl(ctl, client, client, NV0000_CTRL_CMD_GPU_GET_ATTACHED_IDS, &ids, sizeof ids);
    if (st) { fprintf(stderr, "GET_ATTACHED_IDS status=0x%x\n", st); return 1; }

    for (int i = 0; i < NV0000_CTRL_GPU_MAX_ATTACHED_GPUS && ids.gpuIds[i] != NV0000_CTRL_GPU_INVALID_ID; i++) {
        NV0000_CTRL_GPU_GET_ID_INFO_V2_PARAMS info = { .gpuId = ids.gpuIds[i] };
        NV0000_CTRL_GPU_GET_PCI_INFO_PARAMS pci = { .gpuId = ids.gpuIds[i] };
        rm_ctrl(ctl, client, client, NV0000_CTRL_CMD_GPU_GET_ID_INFO_V2, &info, sizeof info);
        rm_ctrl(ctl, client, client, NV0000_CTRL_CMD_GPU_GET_PCI_INFO, &pci, sizeof pci);

        /* The GPU's device node must be registered with this control fd. */
        char path[32]; snprintf(path, sizeof path, "/dev/nvidia%u", info.gpuInstance);
        int gfd = open(path, O_RDWR);
        if (gfd >= 0) {
            nv_ioctl_register_fd_t r = { .ctl_fd = ctl };
            ioctl(gfd, IOC(NV_ESC_REGISTER_FD, nv_ioctl_register_fd_t), &r);
        }

        NvHandle hDev = 0xcaf00000u + i * 2, hSub = hDev + 1;
        NV0080_ALLOC_PARAMETERS dp = { .deviceId = info.deviceInstance };
        NV2080_ALLOC_PARAMETERS sp = { .subDeviceId = 0 };
        int s1 = rm_alloc(ctl, client, client, hDev, NV01_DEVICE_0, &dp, sizeof dp);
        int s2 = s1 ? -1 : rm_alloc(ctl, client, hDev, hSub, NV20_SUBDEVICE_0, &sp, sizeof sp);
        NV2080_CTRL_GPU_GET_INFO_V2_PARAMS gi = { .gpuInfoListSize = 1 };
        gi.gpuInfoList[0].index = NV2080_CTRL_GPU_INFO_INDEX_SURPRISE_REMOVAL_POSSIBLE;
        int s3 = s2 ? -1 : rm_ctrl(ctl, client, hSub, NV2080_CTRL_CMD_GPU_GET_INFO_V2, &gi, sizeof gi);
        printf("%04x:%02x:%02x.0 gpuInstance=%u dev_alloc=0x%x subdev_alloc=0x%x get_info=0x%x "
               "SURPRISE_REMOVAL_POSSIBLE(rm_external)=%s\n",
               pci.domain, pci.bus, pci.slot, info.gpuInstance, s1, s2, s3,
               s3 ? "?" : (gi.gpuInfoList[0].data ? "YES" : "NO"));
        if (!s2) rm_free(ctl, client, hDev, hSub);
        if (!s1) rm_free(ctl, client, client, hDev);
        if (gfd >= 0) close(gfd);
    }
    rm_free(ctl, client, 0, client);
    close(ctl);
    return 0;
}
