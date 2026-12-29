// The light of the Holy theme. It comes from above the window, and its rays fall on the title bar of the page.
#pragma once
#include "../ui/ui.hpp"

namespace cex {

class HolyLight {
  public:
    // Below the title and the controls of the page. The picture stays for the next call.
    void draw(ui::Ui & ui, ui::Rect page);

  private:
    ui::Image picture_;
    float     scale_ = 0;
    bool      dark_  = true;
};

}  // namespace cex
