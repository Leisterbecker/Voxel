#include "ChoiceMenu.hpp"

#include <imgui.h>

#include <format>

namespace game::player {

void ChoiceMenu::open(std::string title, Builder build) {
    title_ = std::move(title);
    build_ = std::move(build);
    entries_ = build_ ? build_() : std::vector<MenuEntry>{};
    open_ = true;
}

void ChoiceMenu::close() {
    open_ = false;
    build_ = {};
    entries_.clear();
}

bool ChoiceMenu::choose(int index) {
    if (!open_ || index < 0 || index >= static_cast<int>(entries_.size())) return false;
    const MenuEntry e = entries_[index]; // the action may rebuild or close the menu
    if (!e.enabled || !e.action) return false;
    e.action();
    if (open_ && build_) entries_ = build_();
    return true;
}

void ChoiceMenu::draw() {
    if (!open_) return;
    if (build_) entries_ = build_();
    const ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.45f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSizeConstraints(ImVec2(320, 0), ImVec2(560, io.DisplaySize.y * 0.8f));
    bool keep = true;
    if (ImGui::Begin(std::format("{}###choicemenu", title_).c_str(), &keep,
                     ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings)) {
        if (entries_.empty()) ImGui::TextDisabled("(leer)");
        for (size_t i = 0; i < entries_.size(); ++i) {
            const MenuEntry& e = entries_[i];
            ImGui::PushID(static_cast<int>(i));
            const bool clickable = e.enabled && e.action;
            if (!clickable) ImGui::BeginDisabled();
            if (ImGui::Selectable(std::format("{}. {}", i + 1, e.label).c_str(), false, 0, ImVec2(0, 0)) && clickable) {
                ImGui::PopID();
                if (!clickable) ImGui::EndDisabled();
                choose(static_cast<int>(i));
                break; // entries may have changed
            }
            if (!clickable) ImGui::EndDisabled();
            if (!e.detail.empty()) {
                ImGui::SameLine();
                ImGui::TextDisabled("%s", e.detail.c_str());
            }
            ImGui::PopID();
        }
        ImGui::Separator();
        ImGui::TextDisabled("Esc schliesst");
    }
    ImGui::End();
    if (!keep) close();
}

} // namespace game::player
