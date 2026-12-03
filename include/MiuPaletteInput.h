#pragma once
#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace MiuCore {
// UTF-16 single-line input state, independent of HWNDs and the document undo stack.
struct PaletteInput {
    static constexpr size_t limit = 128;
    struct State { std::u16string text; size_t head = 0, anchor = 0; };
    State value;
    std::vector<State> past, future;
    std::u16string composition;
    size_t compositionCursor = 0;
    bool composing = false;
    static bool high(char16_t c) { return c >= 0xd800 && c <= 0xdbff; }
    static bool low(char16_t c) { return c >= 0xdc00 && c <= 0xdfff; }
    static float scrollForCaret(float scroll, float caret, float textWidth, float viewport) {
        float visible = std::max(1.0f, viewport-2.0f);
        scroll = std::clamp(scroll,0.0f,std::max(0.0f,textWidth-visible));
        if (caret < scroll) scroll = caret;
        if (caret > scroll+visible) scroll = caret-visible;
        return std::max(0.0f,scroll);
    }
    size_t start() const { return std::min(value.head, value.anchor); }
    size_t end() const { return std::max(value.head, value.anchor); }
    size_t boundary(size_t p) const {
        p = std::min(p, value.text.size());
        if (p && p < value.text.size() && low(value.text[p]) && high(value.text[p-1])) --p;
        return p;
    }
    size_t previous(size_t p) const { return p ? boundary(p-1) : 0; }
    size_t next(size_t p) const {
        if (p >= value.text.size()) return value.text.size();
        return p + (high(value.text[p]) && p+1 < value.text.size() && low(value.text[p+1]) ? 2 : 1);
    }
    static bool space(char16_t c) { return c == u' ' || c == u'\t'; }
    size_t word(size_t p, bool right) const {
        if (right) {
            while (p < value.text.size() && !space(value.text[p])) p = next(p);
            while (p < value.text.size() && space(value.text[p])) p = next(p);
        } else {
            while (p && space(value.text[previous(p)])) p = previous(p);
            while (p && !space(value.text[previous(p)])) p = previous(p);
        }
        return p;
    }
    void select(size_t p, bool extend = false) {
        value.head = boundary(p); if (!extend) value.anchor = value.head;
    }
    void move(bool right, bool extend, bool byWord) {
        if (!extend && start() != end() && !byWord) select(right ? end() : start());
        else select(byWord ? word(value.head,right) : right ? next(value.head) : previous(value.head),extend);
    }
    void selectAll() { value.anchor = 0; value.head = value.text.size(); }
    void save() {
        if (past.size() == 64) past.erase(past.begin());
        past.push_back(value); future.clear();
    }
    bool replace(std::u16string_view raw) {
        std::u16string text;
        size_t capacity = limit - (value.text.size() - (end()-start()));
        for (size_t i=0; i<raw.size() && text.size()<capacity; ++i) {
            char16_t c = raw[i];
            if (c < 32 || c == 127) continue;
            if (high(c)) {
                if (i+1 < raw.size() && low(raw[i+1]) && text.size()+2 <= capacity) {
                    text += c; text += raw[++i];
                }
            } else if (!low(c)) text += c;
        }
        if (value.text.substr(start(),end()-start()) == text) { select(start()+text.size()); return false; }
        save();
        size_t pos = start(); value.text.replace(pos,end()-pos,text); select(pos+text.size()); return true;
    }
    void erase(bool forward, bool byWord = false) {
        State before = value;
        if (start() == end()) value.head = byWord ? word(value.head,forward) : forward ? next(value.head) : previous(value.head);
        if (replace(u"")) past.back() = before;
    }
    void undo(bool redo = false) {
        auto& source = redo ? future : past; auto& target = redo ? past : future;
        if (source.empty()) return;
        target.push_back(value); value = source.back(); source.pop_back();
    }
    void beginComposition() { composing = true; composition.clear(); compositionCursor = 0; }
    void cancelComposition() { composing = false; composition.clear(); compositionCursor = 0; }
    void commitComposition(std::u16string_view text) { replace(text); composition.clear(); compositionCursor = 0; }
    std::u16string display() const {
        if (!composing || composition.empty()) return value.text;
        return value.text.substr(0,start()) + composition + value.text.substr(end());
    }
    size_t displayCaret() const {
        return composing && !composition.empty() ? start()+std::min(compositionCursor,composition.size()) : value.head;
    }
};
}
