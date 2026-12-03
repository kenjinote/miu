// Included inside the Windows Editor class. The query is a native EDIT child;
// candidates are drawn on the existing Direct2D surface, without a dialog/WebView.
MiuCore::CommandPalette commandPalette;
HWND paletteEdit = nullptr;
HFONT paletteFont = nullptr;
bool paletteComposing = false;
float paletteLeft = 0, paletteTop = 16, paletteWidth = 560;
size_t paletteRows = 8;
bool paletteJapanese() const { return PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_JAPANESE; }

static LRESULT CALLBACK paletteEditProc(HWND control, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR data) {
    auto* ed = reinterpret_cast<Editor*>(data);
    if (msg == WM_IME_STARTCOMPOSITION) ed->paletteComposing = true;
    if (msg == WM_IME_ENDCOMPOSITION) ed->paletteComposing = false;
    if (msg == WM_GETDLGCODE) return DLGC_WANTALLKEYS | DLGC_WANTCHARS;
    if (msg == WM_KEYDOWN && !ed->paletteComposing && wp != VK_PROCESSKEY) {
        if (wp == VK_UP || wp == VK_DOWN || wp == VK_PRIOR || wp == VK_NEXT) {
            ed->commandPalette.move(wp == VK_UP ? -1 : wp == VK_DOWN ? 1 : wp == VK_PRIOR ? -8 : 8);
            InvalidateRect(ed->hwnd, nullptr, FALSE); return 0;
        }
        if (wp == VK_RETURN) { ed->executePaletteSelection(); return 0; }
        if (wp == VK_ESCAPE || (wp == 'P' && (GetKeyState(VK_CONTROL) & 0x8000) && (GetKeyState(VK_SHIFT) & 0x8000))) {
            ed->closeCommandPalette(); return 0;
        }
    }
    if (msg == WM_CHAR && (wp == '\r' || wp == 27)) return 0;
    return DefSubclassProc(control, msg, wp, lp);
}
void layoutCommandPalette() {
    RECT rc{}; GetClientRect(hwnd, &rc);
    float w = rc.right / dpiScaleX, h = rc.bottom / dpiScaleY;
    paletteWidth = std::max(1.0f, std::min(560.0f, w - 32));
    paletteLeft = (w - paletteWidth) / 2;
    paletteTop = std::min(16.0f, h * 0.05f);
    paletteRows = static_cast<size_t>(std::clamp((h - paletteTop - 64) / 32, 1.0f, 8.0f));
    if (paletteEdit) {
        RECT old{}; GetWindowRect(paletteEdit, &old); MapWindowPoints(nullptr, hwnd, reinterpret_cast<POINT*>(&old), 2);
        int x = static_cast<int>((paletteLeft + 12) * dpiScaleX), y = static_cast<int>((paletteTop + 10) * dpiScaleY);
        int width = std::max(1, static_cast<int>((paletteWidth - 24) * dpiScaleX));
        int height = std::max(1, static_cast<int>(28 * dpiScaleY));
        if (old.left != x || old.top != y || old.right - old.left != width || old.bottom - old.top != height)
            SetWindowPos(paletteEdit, HWND_TOP, x, y, width, height, SWP_NOACTIVATE);
    }
}
void closeCommandPalette(bool restoreFocus = true) {
    if (!paletteEdit) return;
    HWND control = paletteEdit; paletteEdit = nullptr;
    DestroyWindow(control);
    if (paletteFont) { DeleteObject(paletteFont); paletteFont = nullptr; }
    paletteComposing = false;
    updatePreviewBounds();
    if (restoreFocus) SetFocus(hwnd);
    InvalidateRect(hwnd, nullptr, FALSE);
}
void openCommandPalette() {
    if (paletteEdit) { closeCommandPalette(); return; }
    if (!imeComp.empty()) {
        HIMC context = ImmGetContext(hwnd);
        if (context) { ImmNotifyIME(context, NI_COMPOSITIONSTR, CPS_COMPLETE, 0); ImmReleaseContext(hwnd, context); }
    }
    showHelpPopup = false;
    commandPalette.available = 0;
    if (!undo.undoStack.empty()) commandPalette.available |= MiuCore::NeedsUndo;
    if (!undo.redoStack.empty()) commandPalette.available |= MiuCore::NeedsRedo;
    for (const auto& c : cursors) if (c.hasSelection()) { commandPalette.available |= MiuCore::NeedsSelection; break; }
    for (size_t i = 0; i < MiuCore::commandCount; ++i) {
        commandPalette.labels[i] = paletteJapanese() ? MiuCore::commandCatalog[i].japanese : MiuCore::commandCatalog[i].label;
        UINT resource = 0;
        using MiuCore::CommandId;
        switch (MiuCore::commandCatalog[i].id) {
        case CommandId::Undo: resource = IDS_CTX_UNDO; break;
        case CommandId::Redo: resource = IDS_CTX_REDO; break;
        case CommandId::Cut: resource = IDS_CTX_CUT; break;
        case CommandId::Copy: resource = IDS_CTX_COPY; break;
        case CommandId::Paste: resource = IDS_CTX_PASTE; break;
        case CommandId::SelectAll: resource = IDS_CTX_SELECT_ALL; break;
        case CommandId::Find: resource = IDS_FIND_TITLE; break;
        case CommandId::Replace: resource = IDS_REPLACE_TITLE; break;
        case CommandId::GoToLine: resource = IDS_GOTO_TITLE; break;
        default: break;
        }
        if (resource) {
            auto label = GetResString(resource);
            label = label.substr(0, label.find(L'\t'));
            label.erase(std::remove(label.begin(), label.end(), L'&'), label.end());
            if (!label.empty()) commandPalette.labels[i] = WToUTF8(label);
        }
    }
    commandPalette.search("");
    // The parent uses WS_EX_NOREDIRECTIONBITMAP/DirectComposition. Give the GDI
    // edit its own redirected surface so its text and IME caret remain visible.
    paletteEdit = CreateWindowExW(WS_EX_LAYERED, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
        0, 0, 1, 1, hwnd, reinterpret_cast<HMENU>(7301), GetModuleHandle(nullptr), nullptr);
    if (!paletteEdit) return;
    SetLayeredWindowAttributes(paletteEdit, 0, 255, LWA_ALPHA);
    SetWindowSubclass(paletteEdit, paletteEditProc, 7301, reinterpret_cast<DWORD_PTR>(this));
    SendMessageW(paletteEdit, EM_SETLIMITTEXT, 128, 0);
    SendMessageW(paletteEdit, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(paletteJapanese() ? L"\u30b3\u30de\u30f3\u30c9\u3092\u691c\u7d22\u2026  :\u884c\u756a\u53f7" : L"Search commands\u2026  :line"));
    paletteFont = CreateFontW(-static_cast<int>(16 * dpiScaleY), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    SendMessageW(paletteEdit, WM_SETFONT, reinterpret_cast<WPARAM>(paletteFont), TRUE);
    layoutCommandPalette(); updatePreviewBounds(); SetFocus(paletteEdit);
    InvalidateRect(hwnd, nullptr, FALSE);
}
void updatePaletteQuery() {
    if (!paletteEdit) return;
    wchar_t text[257]{}; GetWindowTextW(paletteEdit, text, 257);
    commandPalette.search(WToUTF8(text));
    InvalidateRect(hwnd, nullptr, FALSE);
}
void executePaletteSelection() {
    if (paletteComposing) return;
    auto id = commandPalette.current();
    if (id == MiuCore::CommandId::None) return;
    int line = commandPalette.mode == MiuCore::PaletteMode::Line ? commandPalette.line : 0;
    closeCommandPalette();
    using MiuCore::CommandId;
    switch (id) {
    case CommandId::NewFile: newFile(); break;
    case CommandId::Open: openFile(); break;
    case CommandId::Save: if (currentFilePath.empty()) saveFileAs(); else saveFile(currentFilePath); break;
    case CommandId::SaveAs: saveFileAs(); break;
    case CommandId::Undo: performUndo(); break;
    case CommandId::Redo: performRedo(); break;
    case CommandId::Cut: cutToClipboard(); break;
    case CommandId::Copy: copyToClipboard(); break;
    case CommandId::Paste: pasteFromClipboard(); break;
    case CommandId::SelectAll: rollbackPadding(); cursors.assign(1, Cursor{pt.length(), 0, getXFromPos(pt.length())}); break;
    case CommandId::Find: showFindDialog(false); break;
    case CommandId::Replace: showFindDialog(true); break;
    case CommandId::GoToLine: if (line) gotoLine(line); else showGoToDialog(); break;
    case CommandId::WordWrap:
        rollbackPadding(); isRectSelecting = false; wordWrapEnabled = !wordWrapEnabled;
        if (wordWrapEnabled) hScrollPos = 0; else vScrollSubLine = 0;
        ensureCaretVisible(); updateScrollBars(); break;
    case CommandId::Preview: togglePreview(); break;
    case CommandId::Comment: toggleComment(); break;
    case CommandId::Uppercase: convertCase(true); break;
    case CommandId::Lowercase: convertCase(false); break;
    case CommandId::JoinLines:
    case CommandId::TrimWhitespace:
        rollbackPadding(); isRectSelecting = false; clearEmmetTabstops();
        if (MiuCore::applyPaletteLineTransform(pt, cursors, undo, lineStarts, id == CommandId::JoinLines)) {
            rebuildLineStarts();
            for (auto& c : cursors) c.desiredX = getXFromPos(c.head);
            updateDirtyFlag(); updateScrollBars(); ensureCaretVisible();
            if (showPreview) updatePreviewContent();
        }
        break;
    case CommandId::ZoomIn: updateFont(currentFontSize * 1.1f); break;
    case CommandId::ZoomOut: updateFont(currentFontSize * 0.9f); break;
    case CommandId::ZoomReset: updateFont(21); break;
    case CommandId::Help: showHelpPopup = true; updatePreviewBounds(); break;
    default: return;
    }
    commandPalette.remember(id);
    InvalidateRect(hwnd, nullptr, FALSE);
}
bool paletteMouse(float x, float y, bool click) {
    if (!paletteEdit) return false;
    size_t rows = std::min(paletteRows, commandPalette.count);
    bool inside = x >= paletteLeft && x <= paletteLeft + paletteWidth && y >= paletteTop && y < paletteTop + 52 + std::max(size_t{1}, rows) * 32;
    if (!inside) { if (click) closeCommandPalette(); return true; }
    if (y >= paletteTop + 48 && rows) {
        size_t index = commandPalette.firstVisible(paletteRows) + static_cast<size_t>((y - paletteTop - 48) / 32);
        if (index < commandPalette.count) {
            if (commandPalette.selected != index) { commandPalette.selected = index; InvalidateRect(hwnd, nullptr, FALSE); }
            if (click) executePaletteSelection();
        }
    }
    return true;
}
void renderCommandPalette() {
    if (!paletteEdit || !rend || !dwFactory) return;
    layoutCommandPalette();
    ID2D1SolidColorBrush *bg = nullptr, *fg = nullptr, *accent = nullptr, *selection = nullptr;
    rend->CreateSolidColorBrush(background, &bg); rend->CreateSolidColorBrush(textColor, &fg);
    rend->CreateSolidColorBrush(D2D1::ColorF(0.1f, 0.5f, 0.9f), &accent); rend->CreateSolidColorBrush(selColor, &selection);
    IDWriteTextFormat* format = nullptr;
    dwFactory->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 14, L"", &format);
    if (!bg || !fg || !accent || !selection || !format) {
        if(bg) bg->Release(); if(fg) fg->Release(); if(accent) accent->Release(); if(selection) selection->Release(); if(format) format->Release(); return;
    }
    format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    size_t rows = std::min(paletteRows, commandPalette.count), first = commandPalette.firstVisible(paletteRows);
    auto rect = D2D1::RectF(paletteLeft, paletteTop, paletteLeft + paletteWidth, paletteTop + 52 + std::max(size_t{1},rows) * 32);
    rend->FillRoundedRectangle(D2D1::RoundedRect(rect, 10, 10), bg);
    rend->DrawRoundedRectangle(D2D1::RoundedRect(rect, 10, 10), selection, 1);
    auto draw = [&](const std::wstring& text, float x, float y, float width, uint64_t mask, bool right) {
        IDWriteTextLayout* layout = nullptr;
        if (SUCCEEDED(dwFactory->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()), format, std::max(1.0f,width), 30, &layout))) {
            if (right) layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
            for (UINT32 i = 0; i < text.size() && i < 64; ++i) if (mask & (uint64_t{1} << i)) {
                layout->SetDrawingEffect(accent, DWRITE_TEXT_RANGE{i,1}); layout->SetFontWeight(DWRITE_FONT_WEIGHT_BOLD,DWRITE_TEXT_RANGE{i,1});
            }
            rend->DrawTextLayout(D2D1::Point2F(x,y), layout, fg, D2D1_DRAW_TEXT_OPTIONS_CLIP);
            layout->Release();
        }
    };
    if (!rows) draw(paletteJapanese() ? L"\u8a72\u5f53\u3059\u308b\u30b3\u30de\u30f3\u30c9\u306f\u3042\u308a\u307e\u305b\u3093" : L"No matching commands", paletteLeft+12,paletteTop+54,paletteWidth-24,0,false);
    for (size_t r = 0; r < rows; ++r) {
        auto result = commandPalette.results[first+r];
        auto* c = MiuCore::commandDescriptor(result.id);
        float y = paletteTop+48+static_cast<float>(r)*32;
        if (first+r == commandPalette.selected) rend->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(paletteLeft+4,y,paletteLeft+paletteWidth-4,y+30),5,5),selection);
        std::wstring label = UTF8ToW(commandPalette.label(result.id));
        if (commandPalette.mode == MiuCore::PaletteMode::Line) label += L" " + std::to_wstring(commandPalette.line);
        float shortcutWidth = paletteWidth > 360 ? 142.0f : 0.0f;
        draw(label,paletteLeft+12,y+6,paletteWidth-24-shortcutWidth,result.matchMask,false);
        if (shortcutWidth) draw(UTF8ToW(c->windowsShortcut),paletteLeft+paletteWidth-shortcutWidth-12,y+6,shortcutWidth,0,true);
    }
    format->Release(); bg->Release(); fg->Release(); accent->Release(); selection->Release();
}
