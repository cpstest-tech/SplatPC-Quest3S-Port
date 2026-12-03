// gx2_imgui_keyboard.h - an on-screen keyboard for the VR menu panel, where
// there is no physical keyboard: the controllers point and click its keys.
// Render thread only, inside an ImGui window.
#pragma once
#include <cstddef>

namespace gx2_imgui_keyboard {

// Keys for letters, digits, space and "_ - . :" that edit `buf` (capacity `cap`, NUL-terminated).
// Returns true when Enter is pressed.
bool build(const char* id, char* buf, size_t cap);

} // namespace gx2_imgui_keyboard
