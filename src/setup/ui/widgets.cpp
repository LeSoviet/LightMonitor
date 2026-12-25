#include "widgets.h"

#include <algorithm>
#include <cwctype>

void TextEdit::set(const std::wstring& s)
{
    text = s;
    caret = text.size();
    anchor = caret;
}

void TextEdit::clear()
{
    text.clear();
    caret = 0;
    anchor = 0;
}

bool TextEdit::has_selection() const
{
    return caret != anchor;
}

void TextEdit::select_all_text()
{
    anchor = 0;
    caret = text.size();
}

void TextEdit::insert(const std::wstring& s)
{
    size_t lo = std::min(caret, anchor), hi = std::max(caret, anchor);
    text.replace(lo, hi - lo, s);
    caret = lo + s.size();
    anchor = caret;
}

void TextEdit::handle_char(wchar_t ch, size_t max_len)
{
    if (ch < 0x20 && ch != L'\t')
        return;
    if (text.size() >= max_len && !has_selection())
        return;
    std::wstring s(1, ch);
    insert(s);
}

bool TextEdit::handle_key(UINT vk, bool ctrl, bool shift)
{
    auto move_caret = [&](size_t pos) {
        if (shift) {
            caret = pos;
        } else {
            caret = pos;
            anchor = pos;
        }
    };
    auto delete_selection = [&]() -> bool {
        if (!has_selection())
            return false;
        size_t lo = std::min(caret, anchor), hi = std::max(caret, anchor);
        text.erase(lo, hi - lo);
        caret = lo;
        anchor = lo;
        return true;
    };
    switch (vk) {
    case VK_LEFT:
        if (ctrl) {
            size_t p = caret;
            while (p > 0 && text[p - 1] == L' ')
                --p;
            while (p > 0 && text[p - 1] != L' ')
                --p;
            move_caret(p);
        } else if (has_selection() && !shift) {
            move_caret(std::min(caret, anchor));
        } else {
            move_caret(caret > 0 ? caret - 1 : 0);
        }
        return true;
    case VK_RIGHT:
        if (ctrl) {
            size_t p = caret;
            while (p < text.size() && text[p] != L' ')
                ++p;
            while (p < text.size() && text[p] == L' ')
                ++p;
            move_caret(p);
        } else if (has_selection() && !shift) {
            move_caret(std::max(caret, anchor));
        } else {
            move_caret(std::min(text.size(), caret + 1));
        }
        return true;
    case VK_HOME:
        move_caret(0);
        return true;
    case VK_END:
        move_caret(text.size());
        return true;
    case VK_BACK:
        if (delete_selection())
            return true;
        if (ctrl) {
            size_t p = caret;
            while (p > 0 && text[p - 1] == L' ')
                --p;
            while (p > 0 && text[p - 1] != L' ')
                --p;
            text.erase(p, caret - p);
            caret = anchor = p;
        } else if (caret > 0) {
            text.erase(caret - 1, 1);
            caret = anchor = caret - 1;
        }
        return true;
    case VK_DELETE:
        if (delete_selection())
            return true;
        if (caret < text.size()) {
            text.erase(caret, 1);
            anchor = caret;
        }
        return true;
    default:
        break;
    }
    if (ctrl && (vk == 'A' || vk == 'a')) {
        select_all_text();
        return true;
    }
    return false;
}

bool rect_contains(RECT r, POINT pt)
{
    return pt.x >= r.left && pt.x < r.right && pt.y >= r.top && pt.y < r.bottom;
}

RECT inset_rect(RECT r, int dx, int dy)
{
    return RECT{ r.left + dx, r.top + dy, r.right - dx, r.bottom - dy };
}

namespace {

void wrap_lines(Canvas& c, const UiFont& font, const std::wstring& text, int max_width,
                std::vector<std::wstring>& lines)
{
    lines.clear();
    if (max_width < 8)
        max_width = 8;
    size_t start = 0;
    while (start <= text.size()) {
        size_t end = text.find(L'\n', start);
        std::wstring paragraph = text.substr(start, end == std::wstring::npos ? std::wstring::npos : end - start);
        if (paragraph.empty()) {
            lines.push_back(L"");
        } else {
            size_t pos = 0;
            while (pos < paragraph.size()) {
                // Grow the longest prefix that fits.
                size_t lo = pos + 1, hi = paragraph.size();
                size_t best = pos + 1;
                while (lo <= hi) {
                    size_t mid = lo + (hi - lo) / 2;
                    SIZE sz = c.text_size(font, paragraph.substr(pos, mid - pos));
                    if (sz.cx <= max_width) {
                        best = mid;
                        lo = mid + 1;
                    } else {
                        if (mid == 0)
                            break;
                        hi = mid - 1;
                    }
                }
                if (best < paragraph.size() && best > pos) {
                    // Prefer breaking at the last space in [pos, best).
                    size_t brk = paragraph.rfind(L' ', best);
                    if (brk != std::wstring::npos && brk > pos)
                        best = brk; // break before the space
                    else if (best == pos)
                        best = pos + 1;
                }
                std::wstring line = paragraph.substr(pos, best - pos);
                while (!line.empty() && line.back() == L' ')
                    line.pop_back();
                lines.push_back(line);
                pos = best;
                while (pos < paragraph.size() && paragraph[pos] == L' ')
                    ++pos;
            }
        }
        if (end == std::wstring::npos)
            break;
        start = end + 1;
        if (start == text.size())
            lines.push_back(L"");
    }
}

} // namespace

int measure_wrapped(Canvas& c, const UiFont& font, const std::wstring& text, int width, int line_height)
{
    std::vector<std::wstring> lines;
    wrap_lines(c, font, text, width, lines);
    return static_cast<int>(lines.size()) * line_height;
}

int draw_wrapped(Canvas& c, const UiFont& font, const std::wstring& text, RECT rect, COLORREF color,
                 int line_height, int max_lines)
{
    std::vector<std::wstring> lines;
    wrap_lines(c, font, text, rect.right - rect.left, lines);
    int y = rect.top;
    int count = 0;
    for (const std::wstring& line : lines) {
        if (count >= max_lines || y + line_height > rect.bottom + line_height / 2)
            break;
        RECT lr{ rect.left, y, rect.right, y + line_height };
        c.text(font, line, lr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, color);
        y += line_height;
        ++count;
    }
    return y - rect.top;
}

void draw_text_edit(Canvas& c, const UiFont& font, const TextEdit& edit, RECT rect, COLORREF text_color,
                    COLORREF hint_color, const std::wstring& placeholder, bool focused, COLORREF bg,
                    COLORREF border, COLORREF accent)
{
    c.boxed(rect.left, rect.top, rect.right, rect.bottom, c.s(6), bg, focused ? accent : border);
    RECT inner = inset_rect(rect, c.s(10), c.s(2));
    const std::wstring& shown = edit.text.empty() ? placeholder : edit.text;
    COLORREF color = edit.text.empty() ? hint_color : text_color;
    if (edit.text.empty()) {
        c.text(font, shown, inner, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, color);
    } else {
        // Horizontal scroll so the caret stays visible.
        SIZE full = c.text_size(font, edit.text);
        int avail = inner.right - inner.left;
        int scroll = 0;
        if (full.cx > avail) {
            SIZE before = c.text_size(font, edit.text.substr(0, edit.caret));
            int caret_x = before.cx;
            scroll = std::max(0, caret_x - avail + c.s(12));
        }
        int clip_l = inner.left, clip_r = inner.right;
        // Draw selection highlight.
        if (focused && edit.has_selection()) {
            size_t lo = std::min(edit.caret, edit.anchor), hi = std::max(edit.caret, edit.anchor);
            SIZE a = c.text_size(font, edit.text.substr(0, lo));
            SIZE b = c.text_size(font, edit.text.substr(0, hi));
            int x1 = inner.left + a.cx - scroll;
            int x2 = inner.left + b.cx - scroll;
            int mid = (rect.top + rect.bottom) / 2;
            c.fill_rect(std::max(clip_l, x1), mid - c.s(9), std::min(clip_r, x2), mid + c.s(9),
                        blend_color(accent, bg, 0.35));
        }
        c.text(font, edit.text, RECT{ clip_l - scroll, inner.top, clip_r + full.cx + scroll, inner.bottom },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, text_color);
        if (focused) {
            SIZE before = c.text_size(font, edit.text.substr(0, edit.caret));
            int caret_x = inner.left + before.cx - scroll;
            if (caret_x >= clip_l - 1 && caret_x <= clip_r)
                c.fill_rect(caret_x, rect.top + c.s(7), caret_x + c.s(1), rect.bottom - c.s(7), accent);
        }
    }
}

int scroll_max(int total, int visible)
{
    return std::max(0, total - visible);
}

RECT scrollbar_thumb_rect(RECT track, int total, int visible, int offset)
{
    int h = track.bottom - track.top;
    if (total <= visible || total <= 0 || h <= 0)
        return RECT{ track.left, track.top, track.right, track.top };
    int thumb_h = std::max(24, static_cast<int>(static_cast<long long>(h) * visible / total));
    int max_off = scroll_max(total, visible);
    int y = track.top;
    if (max_off > 0)
        y += static_cast<int>(static_cast<long long>(h - thumb_h) * offset / max_off);
    return RECT{ track.left, y, track.right, y + thumb_h };
}

void draw_scrollbar(Canvas& c, RECT track, int total, int visible, int offset, bool hover,
                    bool dragging, const Theme& theme)
{
    if (total <= visible)
        return;
    const int gutter = track.right - track.left;
    const int bar_w = hover || dragging ? c.s(8) : c.s(4);
    int cx = (track.left + track.right) / 2;
    RECT thumb = scrollbar_thumb_rect(track, total, visible, offset);
    COLORREF base = blend_color(theme.bg, theme.text, theme.dark ? 0.22 : 0.24);
    COLORREF color = hover || dragging ? theme.text2 : base;
    c.round_fill(cx - bar_w / 2, thumb.top, cx + (bar_w - bar_w / 2), thumb.bottom, bar_w / 2, color);
    (void)gutter;
}

int scrollbar_offset_from_point(RECT track, POINT pt, int total, int visible, int current_offset)
{
    int max_off = scroll_max(total, visible);
    if (max_off <= 0)
        return 0;
    RECT thumb = scrollbar_thumb_rect(track, total, visible, current_offset);
    if (pt.y >= thumb.top && pt.y < thumb.bottom)
        return current_offset; // drag handled by caller with delta
    int h = track.bottom - track.top;
    int thumb_h = thumb.bottom - thumb.top;
    int usable = std::max(1, h - thumb_h);
    int pos = (pt.y - track.top) - thumb_h / 2;
    if (pos < 0)
        pos = 0;
    if (pos > usable)
        pos = usable;
    return static_cast<int>(static_cast<long long>(pos) * max_off / usable);
}

std::wstring ellipsize_middle(Canvas& c, const UiFont& font, const std::wstring& text, int max_width)
{
    if (text.empty() || c.text_size(font, text).cx <= max_width)
        return text;
    const std::wstring ell = L"...";
    if (max_width <= c.text_size(font, ell).cx)
        return ell;
    size_t keep = text.size();
    while (keep > 2) {
        --keep;
        size_t head = (keep + 1) / 2;
        size_t tail = keep - head;
        std::wstring candidate = text.substr(0, head) + ell + text.substr(text.size() - tail);
        if (c.text_size(font, candidate).cx <= max_width)
            return candidate;
    }
    return ell;
}
