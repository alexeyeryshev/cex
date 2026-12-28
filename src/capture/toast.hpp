// A small pill of glass at the top of the screen: "Capturing in 3s", or an error.
//
//     toast.progress("Capturing in 3s");
//     toast.error("Could not start screen recording.");
#pragma once
#include "../base/async.hpp"
#include "../ui/window.hpp"

namespace cex {

class Toast : NoCopy {
  public:
    explicit Toast(bool windows = true) : windows_(windows) {}
    void progress(std::string text);  // Until the next call.
    void error(std::string text);     // For 6.5 seconds, or until the user closes it.
    void hide();
    [[nodiscard]] const std::string & text() const { return text_; }
    [[nodiscard]] ui::Size            size() const;
    void                              draw(ui::Ui & ui);

  private:
    void show(std::string text, bool error);

    bool                        windows_, error_ = false;
    std::string                 text_;
    std::unique_ptr<ui::Window> window_;
    Timer                       close_;
};

}  // namespace cex
