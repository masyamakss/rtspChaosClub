#pragma once

struct Options {
    int httpPort = 47774;
    int rtspPort = 34345;
    bool demo = false;
#ifdef CHAOS_DESKTOP
    bool headless = false;
#else
    bool headless = true;
#endif
};

int run(const Options&);
