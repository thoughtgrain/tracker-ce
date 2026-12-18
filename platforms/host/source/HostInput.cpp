#include "HostInput.h"

#include <cstdlib>
#include <cstring>

namespace
{
struct Named
{
    const char* name;
    int button;
};

// interfaceDefs.h
constexpr Named kButtons[] = {
    { "s1", 0 },          { "s2", 1 },          { "s3", 2 },           { "s4", 3 },
    { "s5", 4 },          { "s6", 5 },          { "s7", 6 },           { "s8", 7 },
    { "params", 8 },      { "perform", 9 },     { "file", 10 },        { "config", 11 },
    { "master", 12 },     { "sampleload", 13 }, { "sampleplay", 14 },  { "sampleedit", 15 },
    { "samplerec", 16 },  { "song", 17 },       { "note", 18 },        { "instr", 19 },
    { "fx2", 20 },        { "vol", 20 },        { "fx1", 21 },         { "fx", 21 },
    { "pattern", 22 },    { "play", 23 },       { "copy", 24 },        { "insert", 25 },
    { "up", 26 },         { "delete", 27 },     { "rec", 28 },         { "shift", 29 },
    { "left", 30 },       { "down", 31 },       { "right", 32 },       { "mini-middle", 33 },
    { "mini-menu", 34 },  { "mini-fn1", 35 },   { "mini-fn2", 36 },    { "mini-fn3", 37 },
    { "mini-fn4", 38 },   { "mini+10", 39 },    { "mini+1", 40 },      { "mini-1", 41 },
    { "mini-10", 42 },    { "game", 43 },
};

const char* const kNames[] = {
    "s1..s8",   "params",     "perform",    "file",       "config",    "master",
    "sampleload", "sampleplay", "sampleedit", "samplerec", "song",      "note",
    "instr",    "fx1 (fx)",   "fx2 (vol)",  "pattern",    "play",      "copy",
    "insert",   "up",         "delete",     "rec",        "shift",     "left",
    "down",     "right",      "game",       "mini-middle", "mini-menu", "mini-fn1..4",
    "mini+10",  "mini+1",     "mini-1",     "mini-10",    "pad0..pad47", "encoder",
};
} // namespace

namespace hostInput
{
Control find(const std::string& name)
{
    Control c;
    for (const Named& n : kButtons)
    {
        if (name == n.name)
        {
            c.kind = Control::kButton;
            c.index = n.button;
            return c;
        }
    }
    if (name.rfind("pad", 0) == 0 && name.size() > 3)
    {
        char* end = nullptr;
        const long n = strtol(name.c_str() + 3, &end, 10);
        if (*end == 0 && n >= 0 && n < 48)
        {
            c.kind = Control::kPad;
            c.index = (int)n;
        }
        return c;
    }
    if (name == "encoder")
        c.kind = Control::kEncoder;
    return c;
}

const char* const* names(int& count)
{
    count = (int)(sizeof(kNames) / sizeof(kNames[0]));
    return kNames;
}
} // namespace hostInput
