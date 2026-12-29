// The frame of the main window in the Holy theme. The page is the window of the grail: two gold bars and a row of pearls go
// around it, and a hexagon of light stands above it. Its rays fall on the title bar of the page.
#pragma once
#include "../ui/ui.hpp"

namespace cex {

class Grail {
  public:
    // For the space between the sidebar and the content of the page. The pictures of the last call stay for the next one.
    void draw(ui::Ui & ui, ui::Rect page);

  private:
    struct Look {
        ui::Rect page;
        float    scale = 0;
        bool     dark  = true;
        bool     operator==(const Look &) const = default;
    };
    struct Part {
        ui::Rect  at;
        ui::Image picture;
    };
    Look              look_;
    std::vector<Part> parts_;  // The frame.
    ui::Image         light_;
};

}  // namespace cex
