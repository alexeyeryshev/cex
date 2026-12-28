// The view of the first-run guide: the page of the flow, the page before it while it fades out, and the download that flies between them.
#pragma once
#include "../hud/waveform.hpp"
#include "flow.hpp"
#include "strike.hpp"

namespace cex::guide {

inline constexpr Size kPageSize{ 980, 760 };

// One page at one moment.
struct Show {
    Page                page;
    float               now;  // Seconds since it opened.
    float               w, h;
    bool                still = false;  // Reduced motion.
    std::optional<Rect> from  = {};     // The download comes from here.
    bool                flown = false;  // The download is on its way to the next page.

    [[nodiscard]] float middle() const { return w / 2; }
    // The parts of a page come in one after the other. `rank` is the place in this order.
    [[nodiscard]] Pose rise(float rank, float travel = 8) const {
        if (still) return { .alpha = spring(now, .2f) };
        const float k = spring(now - .05f * rank, .34f);
        return { .dy = travel * (1 - k), .alpha = k };
    }
    [[nodiscard]] Pose arrive(float since) const { return { .scale = still ? 1 : .97f + .03f * spring(since, .3f), .alpha = spring(since, .3f) }; }
    // Things in the way of the download come in after it.
    [[nodiscard]] float landed() const { return from ? spring(now - .38f, .24f) : 1; }
};

class Guide : NoCopy {
  public:
    explicit Guide(Flow & flow) : flow_(flow) {}
    void view(ui::Ui & ui);

    Fn<float()> volume;   // The loudness of the microphone, for the practice.
    ui::Image   photo;    // The face of Jay.
    Painter     painter;  // For the voice pill and for sparks.

  private:
    struct Pill {
        Pill() { scope.height = 26; }
        hud::Oscilloscope scope;
        bool              up     = false;  // It shows, and when it came or went.
        float             turned = -100;
    };

    void step(ui::Ui & ui);
    void keys(ui::Ui & ui);
    void draw(Pen & p, const Show & s, const Pill & pill);

    // The parts of the pages `setup` and `waiting`: a bar for the download, and what helps after a failure.
    struct SetupParts {
        bool                          failed, way_out, another;
        std::vector<std::string_view> why, note;
        Rect                          bar;
    };

    // The pages.
    void setup(Pen & p, const Show & s, const Pill & pill);  // Also the page `waiting`.
    void download(Pen & p, const Show & s, const SetupParts & parts);
    void models(Pen & p, const Show & s);
    void permissions(Pen & p, const Show & s);
    void demo(Pen & p, const Show & s, const Pill & pill);
    void sketch(Pen & p, const Show & s);
    void practice(Pen & p, const Show & s, const Pill & pill);
    void score(Pen & p, const Show & s);
    [[nodiscard]] float scroll_room() const;  // Of the answers on the score card.
    void ready(Pen & p, const Show & s);
    void login(Pen & p, const Show & s, float y);

    // What the pages share.
    void                heading(Pen & p, const Show & s, float y, std::string_view title, std::string_view lead, float lead_y = 40);
    void                corner_pill(Pen & p, Rect r);
    [[nodiscard]] Rect  corner_rect(const Show & s) const;
    [[nodiscard]] bool  has_corner_pill(Page page) const;
    [[nodiscard]] SetupParts setup_parts(const Show & s) const;
    [[nodiscard]] Rect       download_rect(const Show & s) const;  // Where the page shows the download.
    enum class Note : uint8_t { none, privacy, microphone };
    [[nodiscard]] Note  note(Page page) const;
    void                foot(Pen & p, const Show & s, Note note, float alpha);
    void                chrome(Pen & p, const Show & s);  // "Back" and "Skip".
    [[nodiscard]] bool  leads_back(Page page) const;
    [[nodiscard]] float skip_since(const Show & s) const;  // Seconds since the demo shows its own "Skip".
    Layer               start_pill(const Pen & p, const Pill & pill, Point middle, float size, float alpha);

    // The words about the download and the shortcut.
    [[nodiscard]] float                    fraction() const;
    [[nodiscard]] std::string              percent() const;
    [[nodiscard]] std::string              amount() const;
    [[nodiscard]] std::string_view         language() const { return flow_.chosen().multilingual ? "Multilingual" : "English"; }
    [[nodiscard]] std::string_view         verb() const;  // "Hold", "Tap", or "Double-tap".
    // The keys of the shortcut: what the text says, and the key on the picture of the keyboard.
    struct Cap {
        std::string label;
        uint8_t     key = 0;
    };
    [[nodiscard]] std::vector<Cap>         caps() const;
    [[nodiscard]] std::vector<std::string> labels() const;

    Flow &   flow_;
    Pictures pictures_;
    Pill     pill_, last_pill_;
    hud::Loudness loudness_;
    Page    seen_ = Page::setup;  // The page of the last frame.
    float   opened_ = -1, pill_time_ = 0;
    std::map<std::pair<int, float>, Strike> strikes_;  // By the number of the message, and the pixels for each point.
};

// Buttons in a row around the middle. Returns the number of the pressed one, or -1.
int button_row(Pen & p, Point middle, std::initializer_list<std::pair<std::string_view, ButtonLook>> buttons, ui::Here here = {});

}  // namespace cex::guide
