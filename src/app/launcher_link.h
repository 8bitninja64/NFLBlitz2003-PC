// The game's launcher (launcher.exe / launcher next to the game, the packages' Recomp Hub).
#pragma once

namespace launcher {

// Started with no arguments and not by a launcher, a test or a restart: starts the launcher next to
// the game and returns true (the game then exits). False: play.
bool openInsteadOfGame(int argc, char** argv);

// Started by the launcher (RECOMP_HUB_RETURN): hides the game's own console window.
void hideConsoleUnderLauncher();

// Menu > Open Launcher is offered: a launcher waits for the game (RECOMP_HUB_RETURN) or is next to it.
bool available();

// Asks the waiting launcher to open when the game has closed, or starts the one next to the game.
// True: the caller quits the game.
bool open();

// Before the game starts itself again (update, Restart now): the new process plays directly, and a
// waiting launcher is not asked to open by it.
void forgetWaitingLauncher();

}  // namespace launcher
