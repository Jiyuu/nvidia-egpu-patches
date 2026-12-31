/* SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "definitions.inc"

typedef bool NvBool;
typedef uint32_t NvU32;

#define NV_FALSE false
#define NV_TRUE true

enum { NV_LOG_LEVEL_NOTICE };
enum { PDB_PROP_GPU_IS_EXTERNAL_GPU };

typedef struct
{
    NvBool thunderbolt_attached;
    NvBool pci_removable;
    NvBool is_external_gpu;
    NvU32 external_gpu_status;
    NvU32 flags;
    unsigned int notices;
    char notice[160];
} nv_state_t;

typedef struct gpu OBJGPU;

struct gpu
{
    nv_state_t nv;
    NvBool gsp;
    NvBool external;
    unsigned int gsp_calls;
    unsigned int property_writes;
    void (*setProperty)(OBJGPU *, int, NvBool);
    NvBool (*getProperty)(OBJGPU *, int);
};

typedef void OBJCL;

#define NV_GET_NV_STATE(gpu) (&(gpu)->nv)
#define portAtomicSetU32(field, value) (*(field) = (value))

static NvBool RmCheckGspForExternalGpu(OBJGPU *gpu, OBJCL *cl)
{
    (void)cl;
    gpu->gsp_calls++;
    return gpu->gsp;
}

static void set_property(OBJGPU *gpu, int property, NvBool value)
{
    assert(property == PDB_PROP_GPU_IS_EXTERNAL_GPU);
    assert(value == NV_TRUE);
    gpu->property_writes++;
    gpu->external = value;
}

static NvBool get_property(OBJGPU *gpu, int property)
{
    assert(property == PDB_PROP_GPU_IS_EXTERNAL_GPU);
    return gpu->external;
}

static void nv_dev_printf(nv_state_t *nv, int level, const char *format, ...)
    __attribute__((format(printf, 3, 4)));

static void nv_dev_printf(nv_state_t *nv, int level, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    assert(level == NV_LOG_LEVEL_NOTICE);
    vsnprintf(nv->notice, sizeof(nv->notice), format, args);
    nv->notices++;
    va_end(args);
}

static void
#include "check.inc"

/* Model only the boot mismatch and legacy flag condition in osHandleGpuLost(). */
static void handle_gpu_lost(OBJGPU *pGpu, NvU32 pmc_boot_0, NvU32 expected_boot_0)
{
    nv_state_t *nv = NV_GET_NV_STATE(pGpu);

    if (pmc_boot_0 != expected_boot_0)
    {
        #include "lost-flag.inc"
    }
}

static void check_recovered_mmio(NvBool gsp)
{
    OBJGPU gpu = {
        .nv.thunderbolt_attached = true,
        .gsp = gsp,
        .setProperty = set_property,
        .getProperty = get_property,
    };
    const NvU32 expected_boot_0 = 0x12345678;
    NvU32 pmc_boot_0 = expected_boot_0;

    RmCheckForExternalGpu(&gpu, NULL);
    assert(gpu.external == gsp);
    assert(gpu.nv.is_external_gpu == gsp);

    handle_gpu_lost(&gpu, pmc_boot_0, expected_boot_0);
    assert(!(gpu.nv.flags & NV_FLAG_IN_SURPRISE_REMOVAL));

    pmc_boot_0 = UINT32_MAX;
    handle_gpu_lost(&gpu, pmc_boot_0, expected_boot_0);
    pmc_boot_0 = expected_boot_0;
    handle_gpu_lost(&gpu, pmc_boot_0, expected_boot_0);
    assert(!!(gpu.nv.flags & NV_FLAG_IN_SURPRISE_REMOVAL) == gsp);
}

static void check_reinitialization(void)
{
    OBJGPU gpu = {
        .gsp = true,
        .setProperty = set_property,
        .getProperty = get_property,
    };

    RmCheckForExternalGpu(&gpu, NULL);
    assert(gpu.external && gpu.nv.is_external_gpu);
    assert(gpu.property_writes == 1);

    /* A negative verdict leaves both prior positive values untouched. */
    gpu.gsp = false;
    RmCheckForExternalGpu(&gpu, NULL);
    assert(gpu.external && gpu.nv.is_external_gpu);
    assert(gpu.property_writes == 1);

    /* RM teardown clears its property; the PCI binding's nv_state_t survives. */
    gpu.external = false;
    RmCheckForExternalGpu(&gpu, NULL);
    assert(!gpu.external);
    assert(gpu.property_writes == 1);
    assert(gpu.nv.is_external_gpu);
    assert(gpu.nv.external_gpu_status == NV_EXTERNAL_GPU_NO);
    assert(gpu.nv.notices == 1);
    handle_gpu_lost(&gpu, UINT32_MAX, 0x12345678);
    assert(!(gpu.nv.flags & NV_FLAG_IN_SURPRISE_REMOVAL));
}

#define seq_printf(buffer, ...) \
    snprintf(buffer + strlen(buffer), sizeof(buffer) - strlen(buffer), __VA_ARGS__)

static void check_report(nv_state_t *nv, const char *expected)
{
    NvU32 external_gpu_status = nv->external_gpu_status;
    char s[128] = "";
    char report[128];

    #include "report.inc"
    snprintf(report, sizeof(report), "%sExternal GPU policy: %s\n", expected,
             external_gpu_status == NV_EXTERNAL_GPU_UNKNOWN ? "unknown" :
             nv->is_external_gpu ? "stock-external" : "stock-internal");
    assert(strcmp(s, report) == 0);
}

static void check_verdicts(bool prior_rm_external, bool prior_pci_external)
{
    for (int gsp = 0; gsp <= 1; gsp++)
    {
        for (int tbt = 0; tbt <= 1; tbt++)
        {
            for (int removable = 0; removable <= 1; removable++)
            {
                OBJGPU gpu = {
                    .nv.thunderbolt_attached = tbt,
                    .nv.pci_removable = removable,
                    .nv.is_external_gpu = prior_pci_external,
                    .gsp = gsp,
                    .external = prior_rm_external,
                    .setProperty = set_property,
                };
                NvBool expected = gsp || tbt;
                char notice[160];

                check_report(&gpu.nv, "External GPU: Unknown\n");

                RmCheckForExternalGpu(&gpu, NULL);
                RmCheckForExternalGpu(&gpu, NULL);
                assert(gpu.gsp_calls == 2);
                assert(gpu.external == (prior_rm_external || gsp));
                assert(gpu.property_writes == (gsp ? 2U : 0U));
                assert(gpu.nv.is_external_gpu == (prior_pci_external || gsp));
                assert(gpu.nv.external_gpu_status ==
                       (expected ? NV_EXTERNAL_GPU_YES : NV_EXTERNAL_GPU_NO));
                assert(gpu.nv.notices == 1);
                snprintf(notice, sizeof(notice),
                         "eGPU classification: stock=%d thunderbolt=%d removable=%d -> reported=%d\n",
                         gsp, tbt, removable, expected);
                assert(strcmp(gpu.nv.notice, notice) == 0);
                check_report(&gpu.nv, expected ? "External GPU: Yes\n" : "External GPU: No\n");
            }
        }
    }
}

int main(void)
{
    check_reinitialization();
    check_recovered_mmio(false);
    check_recovered_mmio(true);
    check_verdicts(true, false);
    check_verdicts(true, true);
    check_verdicts(false, false);
    check_verdicts(false, true);
    puts("PASS T4 32 verdicts, stock set-on-positive policy, once-per-generation logging, procfs, stock GSP, re-init and recovered MMIO checks");
    return 0;
}
