#ifndef USDBRAIN_UNITY_TEST_SCRIPT_H
#define USDBRAIN_UNITY_TEST_SCRIPT_H

/* The input script the three runs of the Unity plugin's cross-check share:
 * the C++ reference (brainUnityFixtures, through brainRuntime and
 * brainRig), the C reference (brainUnityReference, through brain_c and
 * brain_rig_c) and the C# run (UsdBrain.Standalone.Tests, through
 * P/Invoke). Script.cs in the C# tests is a line-for-line copy; change
 * both together. C99, test-only. */

#include <stdint.h>

#define SCRIPT_LAST_TICK 60u
#define SCRIPT_DRAG_FIRST 16u
#define SCRIPT_DRAG_LAST 19u
#define SCRIPT_DRAG_VALUE 7.0f
#define SCRIPT_AI_OFF_TICK 40u
#define SCRIPT_AI_ON_TICK 46u
#define SCRIPT_SENSOR_CONFIDENCE 0.75f

/* The Move the Player source pushes before tick `tick`; 0 for none. */
static inline int
script_player_move(uint64_t tick, float out[2])
{
    if (tick >= 3 && tick <= 9) {
        out[0] = 1.5f + 0.25f * (float)tick;
        out[1] = 0.125f * (float)tick;
        return 1;
    }
    if (tick == 10 || tick == 11) {
        out[0] = 0.0f;
        out[1] = 0.0f;
        return 1;
    }
    if (tick >= 25 && tick <= 27)
        return 0;
    if (tick >= 12) {
        out[0] = 1.0f;
        out[1] = 0.25f;
        return 1;
    }
    return 0;
}

/* The Move the Ai source pushes before tick `tick`; 0 for none. Ticks
 * 41..43 fall while the source is off, so those pushes are refused. */
static inline int
script_ai_move(uint64_t tick, float out[2])
{
    if ((tick >= 5 && tick <= 6) || (tick >= 25 && tick <= 27) ||
        (tick >= 41 && tick <= 43)) {
        out[0] = 0.5f;
        out[1] = -0.5f - 0.0625f * (float)tick;
        return 1;
    }
    return 0;
}

/* The answer to the n-th query_sensor call of the run (n from 1): none
 * when n is a multiple of 3, else 0.25 * n as a float. */
static inline int
script_sensor_answer(uint32_t n, float *value)
{
    if (n % 3u == 0u)
        return 0;
    *value = 0.25f * (float)n;
    return 1;
}

#endif
