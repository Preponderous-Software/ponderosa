// The two panels for getting to a street or a saved spot while playing: street search (/) and bookmarks (K). What is
// typed, which row is chosen, what a key or a click means. Pure, so tested without a GPU: main.cpp carries out the action
// a key or click returns (moving the player, saying a message) and draws the rows. The start screen has the same two
// lists; these are for a player who is already in the city.
#pragma once

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <functional>
#include <string>
#include <vector>

#include "settings.h"
#include "street_index.h"

namespace ponderosa {

// USB HID scancodes the panels answer to.
constexpr int kPanelEnter = 40, kPanelEscape = 41, kPanelBackspace = 42, kPanelSpace = 44, kPanelSlash = 56, kPanelDelete = 76, kPanelKeypadEnter = 88,
              kPanelDown = 81, kPanelUp = 82, kPanelK = 14, kPanelS = 22, kPanelU = 24, kPanelX = 27;
constexpr size_t kStreetRows = 6, kMaxQuery = 40;

enum class SpotKind { None, Streets, Bookmarks };

struct SpotRow {
    enum Kind { Message, Street, Save, Go, Undo } kind = Message;
    std::string text;
    size_t index = 0;  // the street match or bookmark it stands for
};

struct SpotAction {
    enum Kind { None, Close, GoStreet, GoBookmark, Save, Deleted, Undone, Full } kind = None;
    size_t index = 0;  // the street spot (into the list the panel was opened with) or the bookmark
    std::string name;  // what a message about it names
};

class SpotPanels {
public:
    using Namer = std::function<std::string(const Bookmark&)>;

    SpotKind open() const { return open_; }
    const std::string& query() const { return query_; }
    size_t selected() const { return sel_; }
    bool canUndo() const { return undo_; }

    // `spots` must outlive the panel. Only streets worth offering belong in it (those with a tile).
    void openStreets(const std::vector<StreetSpot>* spots) {
        spots_ = spots;
        open_ = SpotKind::Streets;
        query_.clear();
        refresh();
    }
    // `marks` is the player's list, changed in place by a delete, an undo or a save. `namer` gives each its row's text.
    void openBookmarks(std::vector<Bookmark>* marks, Namer namer) {
        marks_ = marks;
        namer_ = std::move(namer);
        open_ = SpotKind::Bookmarks;
        sel_ = 0;
    }
    // Closing settles a delete: its Undo row goes with the panel.
    void close() {
        open_ = SpotKind::None;
        undo_ = false;
    }
    void setQuery(const std::string& q) {
        query_.clear();
        text(q.c_str());
    }

    bool full() const { return marks_ && static_cast<int>(marks_->size()) >= kMaxBookmarks; }

    std::vector<SpotRow> rows() const {
        std::vector<SpotRow> out;
        if (open_ == SpotKind::Streets) {
            for (size_t i = 0; i < hits_.size(); ++i) out.push_back({SpotRow::Street, (*spots_)[hits_[i]].name, hits_[i]});
            if (hits_.empty()) out.push_back({SpotRow::Message, query_.empty() ? "Type part of a street name" : "No street matches", 0});
        } else if (open_ == SpotKind::Bookmarks) {
            out.push_back({SpotRow::Save, full() ? "Full: delete one to save another" : "+ Save this spot", 0});
            for (size_t i = 0; i < marks_->size(); ++i) out.push_back({SpotRow::Go, namer_ ? namer_((*marks_)[i]) : "Bookmark " + std::to_string((*marks_)[i].number), i});
            if (undo_) out.push_back({SpotRow::Undo, "Undo: put back Bookmark " + std::to_string(gone_.number), 0});
        }
        return out;
    }
    std::string title() const {
        if (open_ == SpotKind::Streets) return "Street: " + query_ + "_";
        return "Bookmarks: " + std::to_string(marks_ ? marks_->size() : 0) + " of " + std::to_string(kMaxBookmarks);
    }
    std::string hint() const {
        if (open_ == SpotKind::Streets) {
            if (matches_ > hits_.size()) return std::to_string(hits_.size()) + " of " + std::to_string(matches_) + " match: type more. Enter goes";
            return "Type a name. Enter goes. Esc closes";
        }
        const std::vector<SpotRow> all = rows();
        if (sel_ < all.size() && all[sel_].kind == SpotRow::Save) return full() ? "Full: Down to a bookmark, X deletes it" : "Enter saves this spot. Down: your bookmarks";
        return "Enter goes, X deletes, U undoes";
    }

    SpotAction key(int scancode, bool repeat) {
        const size_t count = rows().size();
        if (scancode == kPanelDown && count > 0) {
            sel_ = (sel_ + 1) % count;
            return {};
        }
        if (scancode == kPanelUp && count > 0) {
            sel_ = (sel_ + count - 1) % count;
            return {};
        }
        if (open_ == SpotKind::Streets && scancode == kPanelBackspace) {
            if (!query_.empty()) query_.pop_back();
            refresh();
            return {};
        }
        if (repeat) return {};
        if (scancode == kPanelEscape || (open_ == SpotKind::Bookmarks && scancode == kPanelK)) {
            close();
            SpotAction a;
            a.kind = SpotAction::Close;
            return a;
        }
        if (scancode == kPanelEnter || scancode == kPanelKeypadEnter || (open_ == SpotKind::Bookmarks && scancode == kPanelSpace)) return activate(sel_);
        if (open_ == SpotKind::Bookmarks) {
            if (scancode == kPanelS) return activate(0);
            if (scancode == kPanelU) return undo();
            if (scancode == kPanelX || scancode == kPanelDelete) return erase(sel_);
        }
        return {};
    }
    // Typed characters, for the street search only: letters, digits and a few marks, to 40 characters.
    void text(const char* typed) {
        if (open_ != SpotKind::Streets) return;
        for (const char* c = typed; *c; ++c) {
            const unsigned char ch = static_cast<unsigned char>(*c);
            if ((std::isalnum(ch) || ch == ' ' || ch == '-' || ch == '\'' || ch == '.') && query_.size() < kMaxQuery) query_ += *c;
        }
        refresh();
    }
    // A row picked by a click (from the row under it, as the Places panel finds it).
    SpotAction click(size_t row) {
        if (row >= rows().size()) return {};
        sel_ = row;
        return activate(row);
    }
    // Called by the owner of the list once it has added the spot the Save row asked for: the new row is chosen. A new
    // spot settles the last delete.
    void saved() {
        undo_ = false;
        if (marks_) sel_ = marks_->size();  // after the Save row
    }

private:
    void refresh() {
        hits_.clear();
        matches_ = 0;
        if (spots_) {
            const std::vector<size_t> all = matchStreets(*spots_, query_, static_cast<size_t>(-1));
            matches_ = all.size();
            hits_.assign(all.begin(), all.begin() + static_cast<std::ptrdiff_t>(std::min(all.size(), kStreetRows)));
        }
        sel_ = 0;
    }
    SpotAction activate(size_t row) {
        const std::vector<SpotRow> all = rows();
        if (row >= all.size()) return {};
        SpotAction a;
        a.index = all[row].index;
        a.name = all[row].text;
        switch (all[row].kind) {
        case SpotRow::Street: a.kind = SpotAction::GoStreet; break;
        case SpotRow::Go: a.kind = SpotAction::GoBookmark; break;
        case SpotRow::Save: a.kind = full() ? SpotAction::Full : SpotAction::Save; break;
        case SpotRow::Undo: return undo();
        case SpotRow::Message: break;
        }
        return a;
    }
    SpotAction erase(size_t row) {
        const std::vector<SpotRow> all = rows();
        if (open_ != SpotKind::Bookmarks || row >= all.size() || all[row].kind != SpotRow::Go) return {};
        SpotAction a;
        a.kind = SpotAction::Deleted;
        a.index = all[row].index;
        a.name = all[row].text;
        gone_ = (*marks_)[a.index];
        undo_ = true;
        marks_->erase(marks_->begin() + static_cast<std::ptrdiff_t>(a.index));
        sel_ = std::min(row, rows().size() - 1);
        return a;
    }
    SpotAction undo() {
        SpotAction a;
        if (!undo_) return a;
        if (full() || std::any_of(marks_->begin(), marks_->end(), [&](const Bookmark& b) { return b.number == gone_.number; })) {
            a.kind = SpotAction::Full;
            return a;
        }
        marks_->push_back(gone_);
        std::sort(marks_->begin(), marks_->end(), [](const Bookmark& x, const Bookmark& y) { return x.number < y.number; });
        undo_ = false;
        a.kind = SpotAction::Undone;
        a.name = "Bookmark " + std::to_string(gone_.number);
        for (size_t i = 0; i < marks_->size(); ++i)
            if ((*marks_)[i].number == gone_.number) sel_ = i + 1;
        return a;
    }

    SpotKind open_ = SpotKind::None;
    const std::vector<StreetSpot>* spots_ = nullptr;
    std::vector<Bookmark>* marks_ = nullptr;
    Namer namer_;
    std::string query_;
    std::vector<size_t> hits_;  // indices into spots_
    size_t matches_ = 0;        // every street the query matches, of which hits_ holds the first few
    size_t sel_ = 0;
    Bookmark gone_;
    bool undo_ = false;
};

}  // namespace ponderosa
