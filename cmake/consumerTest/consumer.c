/* Installed-package check, C side: brain_c.h compiles as C and the library
 * reports the versions the CMake package advertises. */

#include "brain_c.h"

#include <stdio.h>

int
main(void)
{
    int failures = 0;
    brain_value value;
    char *error = NULL;
    const uint8_t junk[4] = {1, 2, 3, 4};
    brain_program *program;

    if (brain_api_version() != BRAIN_C_API_VERSION) {
        printf("FAIL brain_api_version() is %u, the header says %u\n",
               (unsigned)brain_api_version(), (unsigned)BRAIN_C_API_VERSION);
        ++failures;
    }
    if (brain_api_version() != EXPECT_C_API_VERSION) {
        printf("FAIL brain_api_version() is %u, the package says %u\n",
               (unsigned)brain_api_version(), (unsigned)EXPECT_C_API_VERSION);
        ++failures;
    }
    if (brain_format_version() != EXPECT_FORMAT_VERSION) {
        printf("FAIL brain_format_version() is %u, the package says %u\n",
               (unsigned)brain_format_version(), (unsigned)EXPECT_FORMAT_VERSION);
        ++failures;
    }

    /* A refused load gives NULL and a message to free. */
    program = brain_load(junk, sizeof(junk), &error);
    if (program != NULL || error == NULL) {
        printf("FAIL brain_load accepted four junk bytes\n");
        ++failures;
    }
    brain_free_string(error);
    brain_program_free(program);

    value.type = BRAIN_FLOAT;
    value.i = 0;
    value.f[0] = value.f[1] = value.f[2] = value.f[3] = 0.0f;
    (void)value;

    printf("brain_c: C API %u, .brainexec format %u\n",
           (unsigned)brain_api_version(), (unsigned)brain_format_version());
    return failures ? 1 : 0;
}
