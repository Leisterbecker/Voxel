#pragma once
// Choice menu (D-P4): a small window with a title and entries (name, state, action), opened by a usable object
// (chest contents, later the portal shrine: destinations with "offen / Stein fehlt / nicht besucht", insert/remove
// stones). The entries are rebuilt every frame from a function, so they always show the current state. Mouse or
// `menu <n>` (scripts) chooses; Esc closes.
#include <functional>
#include <string>
#include <vector>

namespace game::player {

struct MenuEntry {
    std::string label;   // e.g. "Portalstein (Norden) nehmen"
    std::string detail;  // state, greyed, e.g. "offen", "Stein fehlt"
    bool enabled = true;
    std::function<void()> action; // empty = only information
};

class ChoiceMenu {
public:
    using Builder = std::function<std::vector<MenuEntry>()>;
    void open(std::string title, Builder build);
    void close();
    bool isOpen() const { return open_; }
    // Runs the action of entry `index` (0-based, as shown); false if there is none.
    bool choose(int index);
    // ImGui window in the middle of the screen. Closes itself when the builder returns no entries.
    void draw();
    const std::vector<MenuEntry>& entries() const { return entries_; }
    const std::string& title() const { return title_; }

private:
    bool open_ = false;
    std::string title_;
    Builder build_;
    std::vector<MenuEntry> entries_;
};

} // namespace game::player
