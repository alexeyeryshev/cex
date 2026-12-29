// The Vocabulary page: the terms, the replacements, and the spoken snippets of the user.
//
//     window.add(Tab::vocabulary, [&] {
//         return std::make_unique<VocabularyPane>(settings, VocabularyServices{ .import_hex = [&] { return import_from_hex(); } });
//     });
#pragma once
#include "../base/async.hpp"
#include "../store/settings.hpp"
#include "../system/apps.hpp"
#include "../ui/add_bar.hpp"
#include "../window/pane.hpp"

namespace cex {

// Adds the terms of a CSV file or a .hexwords file, and writes such a file. The result is a note for the user.
Result<std::string> import_terms(SettingsStore & settings, const std::string & path);
Result<std::string> export_terms(const Settings & settings, const std::string & path, bool hexwords);

struct VocabularyServices {
    std::function<Task<std::string>()>            import_hex = {};       // Copies the data of Hex, and returns a note for the user.
    std::function<std::string(const FilePanel &)> open = {}, save = {};  // Return a path, or nothing after a cancel. The default: the panels of macOS.
};

class VocabularyPane final : public Pane {
  public:
    explicit VocabularyPane(SettingsStore & settings, VocabularyServices services = {});
    void draw(ui::Ui & ui, ui::Rect page) override;
    void shown() override { reveal_ = true; }
    void hidden() override { note_.clear(); }

    enum class List : uint8_t { terms, replacements, snippets };
    // What the page shows of a term, a replacement, or a snippet.
    struct Entry {
        std::string left, right;
        bool        operator==(const Entry &) const = default;
    };

  private:
    struct Edit {
        size_t        row = 0;
        Entry         before;
        ui::FieldPair fields;
    };
    enum class File : uint8_t { import, csv, hexwords };

    SettingsStore &              settings_;
    VocabularyServices           services_;
    List                         list_ = List::replacements;
    std::array<ui::FieldPair, 3> drafts_;      // The text in the bar, for each list.
    std::optional<Edit>          edit_;        // The open row.
    std::string                  note_;        // The last result or problem. Without one, the page shows a hint.
    std::optional<size_t>        term_rules_;  // How many rules the terms bring. Nothing after a change of the settings.
    uint64_t                     visit_  = 0;
    bool                         reveal_ = false, tap_ = false, importing_ = false;
    Subscription                 on_settings_;
    Alive                        alive_;

    [[nodiscard]] ui::FieldPair &  draft() { return drafts_[std::to_underlying(list_)]; }
    [[nodiscard]] size_t           count() const;
    [[nodiscard]] Entry            entry(size_t row) const;
    [[nodiscard]] std::string_view hint();

    void  header(ui::Ui & ui, ui::Rect page);
    void  toolbar(ui::Ui & ui, ui::Rect area);
    float entries(ui::Ui & ui, ui::Rect area, ui::Rect view, const ui::AddBar & bar);
    float terms_note(ui::Ui & ui, ui::Rect card);
    bool  row(ui::Ui & ui, ui::Rect r, size_t i, const ui::AddBar & bar);  // True after a click on the trash.

    void open_list(ui::Ui & ui, List list);
    void open_row(ui::Ui & ui, size_t row, int field);
    bool leave_row(ui::Ui & ui);  // False if the user must save or cancel first.
    void finish(ui::Ui & ui);     // Closes the open row, or empties the bar.
    void save(ui::Ui & ui);
    bool change(const auto & f);

    Task<> import_hex();
    void   use_file(File kind);
};

}  // namespace cex
