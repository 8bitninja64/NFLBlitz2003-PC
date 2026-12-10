// Replacement entries for the game's archives (<name>.zip + <name>.ziH index), served at the DVD read
// level: the index entry is pointed at a virtual offset past the end of the .zip and reads of that
// range return the replacement bytes, so the game's own file code loads them like any other entry.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace discoverlay {

// Builds replacement bytes from the original entry (empty result: keep the original).
using Builder = std::function<std::vector<uint8_t>(const std::vector<uint8_t>& original)>;

// archive: "shell" (shell.zip + shell.ziH in the disc root); entry: name in the index, case-insensitive.
// Call before the game reads the index (static registration is fine): builders run at the first read.
void add(const std::string& archive, const std::string& entry, Builder build);

// Reads one archive entry straight from the disc (original bytes).
bool readEntry(const std::string& archive, const std::string& entry, std::vector<uint8_t>& out);

// Called by the DVD worker for every read; returns true when the overlay supplied all of [off, off+len).
bool apply(uint64_t discOffset, uint8_t* buf, uint32_t len);

}  // namespace discoverlay
