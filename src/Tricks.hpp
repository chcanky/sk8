#pragma once
// Edit this table to make your own tricks. Turns: 1 = 360 degrees. Time is in seconds: keep it
// under the jump's air time (0.7 by default), or the trick gets hurried to fit.
// How each one moves (by its row here) is in TrickAnims.hpp.
struct Trick { const char* name; int points; float flip, spin, tumble, time; const char* key; };

// Order: right stick up, up-right, right, down-right, down, down-left, left, up-left.
// Rows 8-15 are the same directions while holding LT (keyboard: the "special" key).
inline const Trick TRICKS[16] = {
    {"Ollie",             50,  0,  0,    0, .32f, "key-ollie"},
    {"Kickflip",         150,  1,  0,    0, .46f, "key-kickflip"},
    {"360 Flip",         350,  1,  1,    0, .52f, "key-treflip"},
    {"Pop Shove-it",     120,  0,  .5f,  0, .42f, "key-shove"},
    {"Impossible",       300,  0,  0,    1, .52f, "key-impossible"},
    {"360 Shove-it",     220,  0,  1,    0, .48f, "key-shove360"},
    {"Laser Flip",       380, -1, -1,    0, .54f, "key-laser"},
    {"Heelflip",         150, -1,  0,    0, .46f, "key-heelflip"},
    {"Nightmare Flip",   600,  2,  1,    0, .62f, nullptr},
    {"Double Kickflip",  320,  2,  0,    0, .56f, nullptr},
    {"Hardflip",         300,  1,  .5f,  0, .50f, nullptr},
    {"Varial Flip",      260,  1, -.5f,  0, .50f, nullptr},
    {"Dolphin Flip",     420,  1,  0,    1, .56f, nullptr},
    {"Big Spin Flip",    450,  1,  1.5f, 0, .58f, nullptr},
    {"540 Shove-it",     360,  0,  1.5f, 0, .55f, nullptr},
    {"Double Heelflip",  320, -2,  0,    0, .56f, nullptr},
};
