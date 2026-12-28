// What the paste picker shows: the recent dictations, captures, and annotations, newest first.
//
//     PickList list(std::move(items), now_ms());
//     list.query = "invoice safari";              // Each word must be in the texts, in the name of the app, or in the age.
//     list.filter();
//     if (const PickRow * row = list.row()) ...   // The selected one.
#pragma once
#include "../store/history.hpp"

namespace cex {

struct PickItem {
    enum class Kind : uint8_t { dictation, screenshot, video, sound, annotation };
    Kind        kind  = Kind::dictation;
    int64_t     at_ms = 0;
    std::string text;   // The dictation, or the words of an annotation.
    std::string raw;    // The dictation before the clean-up, if that changed it.
    std::string app;    // Of a dictation, or the destination of an annotation.
    std::string facts;  // "3.2 s audio · Latency 120 ms", "412 KB".
    std::string path;   // A file, or the folder of an annotation.

    static PickItem dictation(const Entry & e, std::string app);
    static PickItem file(const std::string & path, std::string size, int64_t at_ms);  // The extension tells the kind.
    static PickItem annotation(const std::string & folder, std::string words, std::string destination, int64_t duration_ms, int64_t at_ms);
    [[nodiscard]] std::string title() const;    // On one line.
    [[nodiscard]] std::string picture() const;  // A picture or a video for the preview.
};
template <> inline constexpr auto kNames<PickItem::Kind> = names<PickItem::Kind>({ { PickItem::Kind::dictation, "Dictation" }, { PickItem::Kind::screenshot, "Screenshot" },
    { PickItem::Kind::video, "Video" }, { PickItem::Kind::sound, "Audio" }, { PickItem::Kind::annotation, "Annotation" } });

enum class PickScope : uint8_t { all, dictations, shots, videos, annotations };
template <> inline constexpr auto kNames<PickScope> = names<PickScope>({ { PickScope::all, "All" }, { PickScope::dictations, "Dictations" }, { PickScope::shots, "Shots" },
    { PickScope::videos, "Videos" }, { PickScope::annotations, "Annotations" } });

struct PickRow {
    PickItem         item;
    std::string      title, age;
    std::string_view day;    // "Today", "Yesterday", or "Earlier".
    std::string      words;  // For the search, in lowercase.
};

struct PickList : NoCopy {
    PickList(std::vector<PickItem> items, int64_t now_ms);
    void                                 filter(bool keep_selection = false);  // After a change of the scope or the query.
    [[nodiscard]] std::vector<PickScope> scopes() const;                       // Only what the list contains, but always the first two.
    [[nodiscard]] std::string            count() const;                        // "12 items", or "3 of 12".
    [[nodiscard]] const PickRow *        row() const { return selected < shown.size() ? shown[selected] : nullptr; }

    std::vector<PickRow>         all;
    std::vector<const PickRow *> shown;  // What the scope and the query leave.
    PickScope                    scope = PickScope::all;
    std::string                  query;
    size_t                       selected = 0;
};

// What an app gets for an item: a file, a text, or a file and then a text.
struct PickContent {
    std::string file, text;
    bool        operator==(const PickContent &) const = default;
};
// A terminal does not show pictures, so it gets the path of the picture. `app` is the bundle id.
PickContent content_of(const PickItem & item, std::string_view app = {});

}  // namespace cex
