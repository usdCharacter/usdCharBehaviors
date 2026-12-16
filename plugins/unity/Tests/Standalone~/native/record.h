#ifndef USDBRAIN_UNITY_TEST_RECORD_H
#define USDBRAIN_UNITY_TEST_RECORD_H

/* The text record each run of the cross-check writes, one block per tick:
 *
 *     tick <n>
 *     snap <snapshot bytes, lower-case hex>
 *     joints <joint pose matrices as float bytes, lower-case hex>
 *     log <one line per host callback, in call order>
 *     end
 *
 * Callback lines (floats as the hex of their IEEE bits, %08x):
 *     move <vx> <vy> <vz> <dt>
 *     event <output> <phase> <count> {<type>:<i>:<f0>:<f1>:<f2>:<f3>}
 *     sensor <sensor> <answered>
 *     released <rig_input> <commit>
 *
 * The C# tests build the same text (Record.cs). C99, test-only. */

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static inline uint32_t
record_bits(float value)
{
    uint32_t bits;
    memcpy(&bits, &value, sizeof(bits));
    return bits;
}

static inline void
record_hex(FILE *file, const char *label, const void *bytes, size_t size)
{
    const uint8_t *b = (const uint8_t *)bytes;
    size_t k;
    fprintf(file, "%s ", label);
    for (k = 0; k < size; ++k)
        fprintf(file, "%02x", (unsigned)b[k]);
    fputc('\n', file);
}

/* A growing log of the callback lines of one tick. */
typedef struct record_log {
    char text[65536];
    size_t size;
} record_log;

static inline void
record_append(record_log *log, const char *line)
{
    const size_t n = strlen(line);
    if (log->size + n + 6 >= sizeof(log->text))
        return;
    memcpy(log->text + log->size, "log ", 4);
    memcpy(log->text + log->size + 4, line, n);
    log->size += n + 4;
    log->text[log->size++] = '\n';
    log->text[log->size] = '\0';
}

static inline void
record_move(record_log *log, const float velocity[3], float dt)
{
    char line[128];
    snprintf(line, sizeof(line), "move %08x %08x %08x %08x",
             (unsigned)record_bits(velocity[0]), (unsigned)record_bits(velocity[1]),
             (unsigned)record_bits(velocity[2]), (unsigned)record_bits(dt));
    record_append(log, line);
}

/* type, i and f[4] of one value, as brain_value and brain::Value hold. */
static inline void
record_event(record_log *log, uint32_t output, unsigned phase, size_t count,
             const uint8_t *types, const int32_t *is, const float *fs)
{
    char line[4096];
    size_t used;
    size_t k;
    used = (size_t)snprintf(line, sizeof(line), "event %u %u %u",
                            (unsigned)output, phase, (unsigned)count);
    for (k = 0; k < count && used + 64 < sizeof(line); ++k)
        used += (size_t)snprintf(line + used, sizeof(line) - used,
                                 " %02x:%08x:%08x:%08x:%08x:%08x",
                                 (unsigned)types[k], (unsigned)is[k],
                                 (unsigned)record_bits(fs[k * 4 + 0]),
                                 (unsigned)record_bits(fs[k * 4 + 1]),
                                 (unsigned)record_bits(fs[k * 4 + 2]),
                                 (unsigned)record_bits(fs[k * 4 + 3]));
    record_append(log, line);
}

static inline void
record_sensor(record_log *log, uint32_t sensor, int answered)
{
    char line[64];
    snprintf(line, sizeof(line), "sensor %u %d", (unsigned)sensor, answered);
    record_append(log, line);
}

static inline void
record_released(record_log *log, uint32_t input, unsigned commit)
{
    char line[64];
    snprintf(line, sizeof(line), "released %u %u", (unsigned)input, commit);
    record_append(log, line);
}

#endif
