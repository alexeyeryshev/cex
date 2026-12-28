// The picture of a keyboard under the demo. Its keys light up, go down, and melt away around the voice pill.
#pragma once
#include "scene.hpp"

#include <array>

namespace cex::guide {

inline constexpr Size kKeyboardSize{ 472, 172 };

struct Keyboard {
    float enter  = 1;      // How far it came up, 0 to 1.
    float light  = 0.52f;  // Of the keys that nobody uses.
    float hollow = 0;      // How far the keys around the voice pill melted.
    float flash  = 0;      // The red light of the return key after a slip.
    std::array<float, 128> depth{}, glow{};  // Of each key: 1 is down, and 1 is hot.

    void draw(Pen & p, Point at) const;
};

}  // namespace cex::guide
