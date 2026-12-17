// SPDX-License-Identifier: MIT
// What the main window shows, and where. Coordinates are client pixels.
#pragma once
#include "appearance.h"
#include <string>

namespace ui {

// Logical size of the window at 96 DPI; larger windows stretch from here.
constexpr int kWidth = 1222, kHeight = 720, kTitle = 44, kCaptionButton = 46;

// Hover and press state of the painted caption buttons.
struct Caption {
    int hot = 0, down = 0; // HTMINBUTTON, HTMAXBUTTON or HTCLOSE.
};

// The parts of a window that stand in for the system title bar.
struct Chrome {
    bool resizable = false;
    int height = 0; // The draggable strip.
    RECT icon{}, minimize{}, maximize{}, close{};
};

// One component in the table.
struct Row {
    Icon symbol = Icon::Keyboard;
    const wchar_t *name = L"";
    std::wstring subtitle;
    std::wstring installed = L"—", caption, bundled;
    bool outdated = false;
    std::wstring state;
    Tone tone = Tone::Quiet;
    std::wstring detail[2];
    std::wstring note; // Shown under the row only when there is something to do.
    Tone note_tone = Tone::Quiet;
};

// The recommended next step, if any.
struct Banner {
    UINT command = 0; // The row button it stands for; 0 hides the banner.
    std::wstring lead, text, button;
};

struct Layout {
    Chrome chrome;
    RECT mark{}, connection{}, updates{}, timeouts{}, solar{}, rescan{}, help{}, theme{};
    RECT banner{}, banner_button{};
    RECT table{}, head{}, row[3]{}, foot{};
    int column[5]{}, detail_right = 0, content_right = 0;
    RECT flash_kb{}, install{}, flash_radio{}, radio_bt{}, manage{}, service{}, keep{};
    RECT backlight{}, link{}, rgb_off{}, rgb_on{}, test{}, stage{};
    RECT activity{}, activity_head{}, log{}, copy{};
};

struct Fonts {
    HFONT title = nullptr, slash = nullptr, body = nullptr, small = nullptr, caption = nullptr,
          medium = nullptr, button = nullptr, name = nullptr, version = nullptr, heading = nullptr,
          dialog = nullptr, large = nullptr, value = nullptr, field = nullptr, mono = nullptr, detail = nullptr,
          tag = nullptr;
};

} // namespace ui
