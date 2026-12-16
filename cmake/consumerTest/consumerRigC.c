/* A C program on usdBrain::brain_rig_c alone, as the Unity and Unreal
 * plugins link it: the library from the installed prefix, which loads
 * rigExec's two shared libraries from its own directory. Opens a .rigexec
 * and reads its joints. */
#include "brain_rig_c.h"

#include <stdio.h>
#include <stdlib.h>

int
main(int argc, char **argv)
{
    FILE *file;
    long length;
    uint8_t *bytes;
    brain_rig *rig;
    char *error = NULL;
    uint32_t joints;
    double pose[16];

    if (argc != 2)
        return 2;
    if (brain_api_version() != EXPECT_C_API_VERSION ||
        brain_rig_api_version() != BRAIN_RIG_C_API_VERSION ||
        !brain_api_has("brain_rig_open")) {
        printf("the library's versions are not the headers'\n");
        return 1;
    }
    file = fopen(argv[1], "rb");
    if (!file || fseek(file, 0, SEEK_END) != 0 || (length = ftell(file)) <= 0 ||
        fseek(file, 0, SEEK_SET) != 0)
        return 1;
    bytes = (uint8_t *)malloc((size_t)length);
    if (!bytes || fread(bytes, 1, (size_t)length, file) != (size_t)length)
        return 1;
    fclose(file);
    rig = brain_rig_open(bytes, (size_t)length, &error);
    free(bytes);
    if (!rig) {
        printf("brain_rig_open: %s\n", error ? error : "?");
        brain_free_string(error);
        return 1;
    }
    joints = brain_rig_joint_count(rig);
    if (joints == 0 || brain_rig_joint_pose_matrices_d(rig, pose, 1) != joints ||
        pose[15] != 1.0 || brain_rig_rigexec_format() != EXPECT_RIGEXEC_FORMAT_VERSION) {
        printf("unexpected joints or format\n");
        brain_rig_close(rig);
        return 1;
    }
    printf("opened a rig of %u joints through brain_rig_c\n", (unsigned)joints);
    brain_rig_close(rig);
    return 0;
}
