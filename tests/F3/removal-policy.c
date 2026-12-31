// SPDX-License-Identifier: MIT

#include "nv-removal-policy.h"

#include <stdio.h>

_Static_assert(sizeof(((struct nv_removal_key *)0)->uuid) == STOCK_GPU_UUID_LEN,
               "policy UUID width must match stock GPU_UUID_LEN");

static unsigned int tests;
static unsigned int failures;

static void expect_defer(const char *name, bool expected,
                         const struct nv_removal_key *probe,
                         const struct nv_removal_retired *retired,
                         size_t n_retired)
{
    bool actual = nv_removal_should_defer_probe(probe, retired, n_retired);

    tests++;
    if (actual != expected)
    {
        fprintf(stderr, "F3: %s: expected %s, got %s\n", name,
                expected ? "defer" : "allow", actual ? "defer" : "allow");
        failures++;
    }
}

int main(void)
{
    const struct nv_removal_retired lost = {
        .key = {
            .pci_domain = 1,
            .pci_bus = 0x20,
            .pci_device = 1,
            .pci_function = 0,
            .vendor_id = 0x10de,
            .device_id = 0x1234,
            .subsystem_vendor_id = 0x10de,
            .subsystem_device_id = 0x4321,
            .pci_dsn = 0x1234567800000001ULL,
            .uuid = { [STOCK_GPU_UUID_LEN - 1] = 1 },
            .uuid_known = true,
        },
        .confirmed_lost = true,
        .removal_complete = true,
        .gpu_uuid_refs = 1,
    };
    struct nv_removal_key moved = lost.key;
    struct nv_removal_key other;
    struct nv_removal_retired entries[] = { lost, lost, lost };

    expect_defer("no retired GPUs", false, &lost.key, NULL, 0);
    expect_defer("same UUID at the same BDF", true, &lost.key, &lost, 1);

    moved.pci_domain++;
    moved.pci_bus++;
    moved.pci_device++;
    moved.pci_dsn = 0;
    expect_defer("same UUID after a USB4 port change", true, &moved, &lost, 1);

    moved.uuid_known = false;
    expect_defer("moved GPU with no early UUID or DSN", false, &moved, &lost, 1);
    moved.pci_dsn = lost.key.pci_dsn;
    expect_defer("same DSN and IDs after a USB4 port change", true, &moved, &lost, 1);

    other = moved;
    other.pci_dsn++;
    expect_defer("unrelated GPU with unknown UUID and a different DSN",
                 false, &other, &lost, 1);
    other.pci_dsn = 0;
    expect_defer("unrelated GPU with unknown UUID and no DSN",
                 false, &other, &lost, 1);
    other = moved;
    other.subsystem_device_id++;
    expect_defer("same DSN with different subsystem ID", false, &other, &lost, 1);

    other = lost.key;
    other.uuid[STOCK_GPU_UUID_LEN - 1]++;
    expect_defer("different known UUID at the same BDF and DSN", false, &other, &lost, 1);
    other.uuid_known = false;
    expect_defer("same DSN and IDs at the same BDF with unknown UUID",
                 true, &other, &lost, 1);
    other.pci_dsn++;
    expect_defer("different card with identical IDs at a reused BDF", false, &other, &lost, 1);
    other.pci_dsn = 0;
    expect_defer("reused BDF and identical IDs with no serial", false, &other, &lost, 1);
    other.pci_dsn = UINT64_MAX;
    entries[0].key.pci_dsn = UINT64_MAX;
    expect_defer("all-ones DSN does not establish identity", false, &other, entries, 1);

    entries[0] = lost;
    entries[0].gpu_id_refs = 1;
    other = lost.key;
    other.uuid_known = false;
    other.pci_dsn = 0;
    expect_defer("N2 unknown identity at a reused BDF with ID refs", true, &other, entries, 1);
    other.uuid_known = true;
    other.uuid[0]++;
    expect_defer("N2 different card at a reused BDF with ID refs", true, &other, entries, 1);
    other.pci_function++;
    expect_defer("N2 stock GPU ID ignores PCI function", true, &other, entries, 1);
    other.pci_device++;
    expect_defer("N2 distinct GPU ID remains admissible", false, &other, entries, 1);

    entries[0] = lost;
    entries[0].key.uuid_known = false;
    expect_defer("retired UUID unknown and DSN matches", true, &lost.key, entries, 1);
    entries[0].confirmed_lost = false;
    expect_defer("unconfirmed loss with outstanding refs", false, &lost.key, entries, 1);

    entries[0] = lost;
    entries[0].gpu_uuid_refs = 0;
    expect_defer("N1 same device after removal with plain usage refs", false, &lost.key, entries, 1);
    entries[0].gpu_id_refs = 1;
    expect_defer("same device with GPU ID refs only", true, &lost.key, entries, 1);
    entries[0].gpu_id_refs = 0;
    entries[0].gpu_uuid_refs = 1;
    expect_defer("same device with UUID refs only", true, &lost.key, entries, 1);

    entries[0].key.uuid[STOCK_GPU_UUID_LEN - 1]++;
    entries[1].gpu_uuid_refs = 0;
    expect_defer("same device with zero refs", false, &lost.key, &entries[1], 1);
    expect_defer("multiple entries with unrelated refs and a drained match",
                 false, &lost.key, entries, 2);
    expect_defer("multiple entries with a live match last", true, &lost.key, entries, 3);

    entries[1].removal_complete = false;
    moved.uuid_known = true;
    expect_defer("F3-3 moved matching UUID with zero refs during teardown", true, &moved, &entries[1], 1);
    moved.uuid_known = false;
    expect_defer("F3-3 moved matching DSN with zero refs during teardown", true, &moved, &entries[1], 1);
    other = lost.key;
    other.uuid_known = false;
    other.pci_dsn = 0;
    expect_defer("N2 reused BDF with zero refs during teardown", true, &other, &entries[1], 1);

    if (failures != 0)
        return 1;

    printf("F3: %u probe-deferral cases passed\n", tests);
    return 0;
}
