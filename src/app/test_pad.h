// Test hook: a virtual gamepad (BLITZ_VPAD / BLITZ_VPAD_PLAN, see test_pad.cpp). Does nothing without them.
#pragma once

namespace testpad {
void init();  // after aurora_initialize
void poll();  // once per main-loop iteration, before the pads are read
}  // namespace testpad
