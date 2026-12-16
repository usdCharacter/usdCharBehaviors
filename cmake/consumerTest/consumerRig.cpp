// Installed-package check for brainRig: its header finds the rigExec
// headers through the package's find_dependency(rigExec), the link line
// resolves, and the pin it stamps carries the rigExec versions the package
// advertises.

#include "brainRig/rigBinding.h"

#include <cstdio>

int
main()
{
    int failures = 0;
    brain::RigTable table;
    const brain::RigPin pin = brain::MakeRigPin(table);
    if (pin.rigexecFormatVersion != EXPECT_RIGEXEC_FORMAT_VERSION) {
        std::printf("FAIL the pin's .rigexec format is %u, the package says %u\n",
                    unsigned(pin.rigexecFormatVersion),
                    unsigned(EXPECT_RIGEXEC_FORMAT_VERSION));
        ++failures;
    }
    if (pin.registryAbiVersion != EXPECT_RIGEXEC_REGISTRY_ABI_VERSION) {
        std::printf("FAIL the pin's registry ABI is %u, the package says %u\n",
                    unsigned(pin.registryAbiVersion),
                    unsigned(EXPECT_RIGEXEC_REGISTRY_ABI_VERSION));
        ++failures;
    }
    if (pin.tableHash == 0) {
        std::printf("FAIL the hash of a rig table is 0\n");
        ++failures;
    }
    // A host with no inputs behind it refuses every write and counts it.
    brain::RigHost host(nullptr);
    const double value = 1;
    if (host.SetRigInput(0, 0, &value) || host.GetFailureCount() != 1) {
        std::printf("FAIL a RigHost without inputs took a write\n");
        ++failures;
    }
    std::printf("brainRig: .rigexec format %u, op registry ABI %u\n",
                unsigned(pin.rigexecFormatVersion),
                unsigned(pin.registryAbiVersion));
    return failures ? 1 : 0;
}
