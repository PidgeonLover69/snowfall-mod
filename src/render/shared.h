#pragma once
#include "../snow.h"

#include <cstdint>

struct Eye {                       // a camera: unit axes, scale across and up, where it stands
    double right[3], up[3], back[3], at[3], sx, sy;
    double jitter[2];              // how far the picture's grid is off, in halves of the screen
};
struct Seen {                      // what the snow draw of one picture knew
    Eye eye{};
    bool falls = false;
    snow::Fall fall;
    int table = -1;                // where its camera was found
    float proof[8][4] = {};        // the first five rows as the game has them: place, then the four of the view
};
