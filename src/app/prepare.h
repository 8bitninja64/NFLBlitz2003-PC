// --prepare: the first-start compile without a window, for RecompLauncher's setup step.
#pragma once

#include "boot.h"

namespace prepare {

// True when the command line asks for it.
bool requested(int argc, char** argv);

// Checks the disc given with --disc=<path> and compiles the game code from it into boot.userDir,
// printing "progress <0..1> <text>" lines and, on failure, the reason last ("wrong-input game
// <reason>" for a wrong disc). Never shows a window or asks anything. The process exit code.
int run(int argc, char** argv, guest::BootOptions boot);

}  // namespace prepare
