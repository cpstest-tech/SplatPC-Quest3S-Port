#include "gx2_imgui_keyboard.h"

#include <imgui.h>

#include <cctype>
#include <cstring>

namespace gx2_imgui_keyboard {
namespace {

constexpr const char* kRows[] = {"1234567890", "qwertyuiop", "asdfghjkl:", "zxcvbnm_-."};
constexpr int kColumns = 10;
bool s_shift = false;

void append(char* buf, size_t cap, char c) {
    const size_t len = std::strlen(buf);
    if (len + 1 >= cap) return;
    buf[len] = c;
    buf[len + 1] = '\0';
}

} // namespace

bool build(const char* id, char* buf, size_t cap) {
    if (!cap) return false;
    ImGui::PushID(id);
    const ImGuiStyle& style = ImGui::GetStyle();
    const float key = (ImGui::GetContentRegionAvail().x - style.ItemSpacing.x * (kColumns - 1)) / kColumns;
    const ImVec2 key_size(key, key * 0.8f);

    // Every key label is unique, so it is also the key's ImGui id.
    for (const char* row : kRows) {
        for (const char* k = row; *k; ++k) {
            if (k != row) ImGui::SameLine();
            const char c = s_shift ? char(std::toupper(static_cast<unsigned char>(*k))) : *k;
            const char label[2] = {c, '\0'};
            if (ImGui::Button(label, key_size)) append(buf, cap, c);
        }
    }

    const float wide = key * 2.0f + style.ItemSpacing.x;
    if (ImGui::Button(s_shift ? "ABC" : "abc", ImVec2(wide, key_size.y))) s_shift = !s_shift;
    ImGui::SameLine();
    if (ImGui::Button("Space", ImVec2(key * 4.0f + style.ItemSpacing.x * 3.0f, key_size.y))) append(buf, cap, ' ');
    ImGui::SameLine();
    if (ImGui::Button("Del", ImVec2(wide, key_size.y))) {
        const size_t len = std::strlen(buf);
        if (len) buf[len - 1] = '\0';
    }
    ImGui::SameLine();
    const bool enter = ImGui::Button("Enter", ImVec2(wide, key_size.y));
    ImGui::PopID();
    return enter;
}

} // namespace gx2_imgui_keyboard
