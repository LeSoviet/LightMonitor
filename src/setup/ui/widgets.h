#pragma once

#include <string>
#include <vector>

#include "gfx.h"
#include "text.h"
#include "theme.h"
#include "ui_style.h"

// Single-line editable text state used by the search box, profile name and
// dialog prompts. Handles characters plus the usual navigation/editing keys.
struct TextEdit {
    std::wstring text;
    size_t caret = 0;
    size_t anchor = 0;
    bool active = false;

    void set(const std::wstring& s);
    void clear();
    bool has_selection() const;
    void select_all_text();
    void insert(const std::wstring& s);
    void handle_char(wchar_t ch, size_t max_len = 256);
    // Returns true when the key was consumed (VK_LEFT/RIGHT/HOME/END/BACK/
    // DELETE, with shift selection and Ctrl word/line jumps, Ctrl+A).
    bool handle_key(UINT vk, bool ctrl, bool shift);
};

bool rect_contains(RECT r, POINT pt);
RECT inset_rect(RECT r, int dx, int dy);

// Splits text into lines that fit max_width (word wrap, breaks long words)
// and draws them. Returns the height used.
int draw_wrapped(Canvas& c, const UiFont& font, const std::wstring& text, RECT rect, COLORREF color,
                 int line_height, int max_lines = 64);
int measure_wrapped(Canvas& c, const UiFont& font, const std::wstring& text, int width, int line_height);

// Draws a single-line text field with placeholder, selection and caret.
void draw_text_edit(Canvas& c, const UiFont& font, const TextEdit& edit, RECT rect,
                    COLORREF text_color, COLORREF hint_color, const std::wstring& placeholder,
                    bool focused, COLORREF bg, COLORREF border, COLORREF accent);

// Vertical scrollbar. offset is the first visible row, total/visible are row
// counts. The gutter is part of track (already inset by the caller).
void draw_scrollbar(Canvas& c, RECT track, int total, int visible, int offset, bool hover,
                    bool dragging, const Theme& theme);
// New scroll offset when the user clicks/drags at pt (page jump on track).
int scrollbar_offset_from_point(RECT track, POINT pt, int total, int visible, int current_offset);
// Thumb rect for hit-testing the scrollbar.
RECT scrollbar_thumb_rect(RECT track, int total, int visible, int offset);

int scroll_max(int total, int visible);

// Middle-ellipsis for long paths ("C:\Users\...\file.tmp").
std::wstring ellipsize_middle(Canvas& c, const UiFont& font, const std::wstring& text, int max_width);
