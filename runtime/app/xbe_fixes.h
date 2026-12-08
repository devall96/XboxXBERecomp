// Bytes a known tool changes in a game's xbe, set back so the copy runs as the release it was made from. extract-xiso
// (and the tools built on it) patches the media check in default.xbe when it makes or rewrites a disc image, so many
// players' images, their own discs' among them, hold an xbe one byte off the retail one. Only a copy whose xbe then
// matches the release's SHA-1 is taken (game_files.cpp), so a fix can never let another release through.
#pragma once
#include <cstdint>
#include <vector>

namespace app {

struct XbeByte {
    uint32_t offset;     // in the xbe file
    uint8_t patched;     // what the tool writes there
    uint8_t retail;      // what the release has
    const char* tool;    // for the log: "extract-xiso's media check patch"
};

// each fix's byte set back where the xbe holds the patched value; the first set back's tool, nullptr when none was
inline const char* UndoXbeFixes(std::vector<uint8_t>& xbe, const std::vector<XbeByte>& fixes) {
    const char* tool = nullptr;
    for (const XbeByte& fix : fixes) {
        if (fix.offset >= xbe.size() || xbe[fix.offset] != fix.patched) continue;
        xbe[fix.offset] = fix.retail;
        if (!tool) tool = fix.tool;
    }
    return tool;
}

}  // namespace app
