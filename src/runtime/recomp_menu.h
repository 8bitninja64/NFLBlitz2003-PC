// "Recomp Options" in the game's own Options screen (hle_recomp_menu.cpp). The guest-side menu edits
// settings::get() directly and saves; effects that need the window app are passed as flags.
#pragma once

#include <cstdint>

namespace recompmenu {

enum ApplyFlags : uint32_t {
  kApplyDisplay = 1,     // re-apply viewport policy / framebuffer scale
  kApplyFullscreen = 2,  // switch fullscreen to settings::get().fullscreen
  kApplyVolume = 4,      // set the output gain from volume / mute
};

// Pending ApplyFlags since the last call (the window app polls it every frame).
uint32_t takeApply();

}  // namespace recompmenu
