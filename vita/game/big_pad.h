// The Vita's buttons and front touch screen as the larger pages' input (BigMenu): the d-pad, the face buttons, L, R
// and Start; a finger in screen pixels.
#pragma once
#include <psp2/ctrl.h>

#include "big_menu.h"
#include "pad.h"

inline obf::BigMenu::Input big_input(const Pad& p) {
    using B = obf::BigMenu;
    static const struct { unsigned sce, key; } kMap[] = {
        {SCE_CTRL_UP, B::kUp},         {SCE_CTRL_DOWN, B::kDown},       {SCE_CTRL_LEFT, B::kLeft},   {SCE_CTRL_RIGHT, B::kRight},
        {SCE_CTRL_CROSS, B::kCross},   {SCE_CTRL_CIRCLE, B::kCircle},   {SCE_CTRL_SQUARE, B::kSquare}, {SCE_CTRL_TRIANGLE, B::kTriangle},
        {SCE_CTRL_LTRIGGER, B::kL},    {SCE_CTRL_RTRIGGER, B::kR},      {SCE_CTRL_START, B::kStart},
    };
    B::Input in;
    for (const auto& m : kMap)
        if (p.buttons & m.sce) in.held |= m.key;
    in.touch = p.touch, in.tx = p.tx, in.ty = p.ty;
    return in;
}
