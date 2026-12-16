#pragma once

namespace UsdBrain
{
/** Registers the "ShowDebug UsdBrain" display (no-op in Shipping): the
 *  debug target's brain, its active states, Out channels and slots. */
void RegisterDebugDisplay();
void UnregisterDebugDisplay();
} // namespace UsdBrain
