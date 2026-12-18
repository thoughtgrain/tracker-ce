// Names for the front panel's controls, shared by the script runner and the window.
//
// Button numbers are core/interface/core/interfaceDefs.h's (interfaceButton0..43); the
// names are the ones printed on the panel, lower case.
#ifndef HOST_INPUT_H_
#define HOST_INPUT_H_

#include <string>

namespace hostInput
{
struct Control
{
    enum Kind
    {
        kNone,
        kButton,
        kPad,
        kEncoder,
    };
    Kind kind = kNone;
    int index = 0;
};

// "play", "shift", "f1".."f5" (screen buttons 0-7 are "s1".."s8"), "pad0".."pad47",
// "pattern", "note", ... Unknown names give kNone.
Control find(const std::string& name);
// Every name find() knows, for error messages and the README's key map.
const char* const* names(int& count);
} // namespace hostInput

#endif
