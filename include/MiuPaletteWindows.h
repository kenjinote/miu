// Included inside Editor. Direct2D query and candidates share the main HWND.
MiuCore::CommandPalette commandPalette;
MiuCore::PaletteInput paletteInput;
bool paletteOpen=false, paletteDragging=false, paletteCaretVisible=true, paletteSymbolsLoaded=false;
wchar_t paletteHighSurrogate=0;
float paletteLeft=0, paletteTop=16, paletteWidth=560, paletteScroll=0;
size_t paletteRows=8;
POINT paletteLastMouse{};
bool paletteJapanese() const { return PRIMARYLANGID(GetUserDefaultUILanguage())==LANG_JAPANESE; }
static std::wstring paletteWide(std::u16string_view s) { return std::wstring(s.begin(),s.end()); }

void showToast(const std::wstring& msg, UINT durationMs = 1500) {
    zoomPopupText = msg;
    zoomPopupEndTime = GetTickCount64() + durationMs;
    if (hwnd) {
        SetTimer(hwnd, 1, durationMs, nullptr);
        InvalidateRect(hwnd, nullptr, FALSE);
    }
}

void renderToastPill(float clientW, float clientH) {
    if (GetTickCount64() >= zoomPopupEndTime || !rend || zoomPopupText.empty()) return;
    const bool compact = (zoomPopupText.size() > 8);
    float pillW = 160.0f;
    float pillH = compact ? 52.0f : 80.0f;
    IDWriteTextFormat* fmt = nullptr;
    IDWriteTextLayout* toastLayout = nullptr;
    if (compact && dwFactory &&
        SUCCEEDED(dwFactory->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                              DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 15.0f, L"", &fmt))) {
        fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        if (SUCCEEDED(dwFactory->CreateTextLayout(zoomPopupText.c_str(), static_cast<UINT32>(zoomPopupText.size()), fmt, 4096.0f, pillH, &toastLayout)) && toastLayout) {
            DWRITE_TEXT_METRICS tm{};
            if (SUCCEEDED(toastLayout->GetMetrics(&tm))) {
                float maxPillW = std::max(180.0f, clientW - 32.0f);
                pillW = std::clamp(tm.widthIncludingTrailingWhitespace + 44.0f, 180.0f, maxPillW);
            }
            toastLayout->Release();
            toastLayout = nullptr;
        }
        fmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        fmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    D2D1_RECT_F popupRect = D2D1::RectF((clientW - pillW) * 0.5f, (clientH - pillH) * 0.5f,
                                        (clientW + pillW) * 0.5f, (clientH + pillH) * 0.5f);
    ID2D1SolidColorBrush* popupBg = nullptr;
    ID2D1SolidColorBrush* popupText = nullptr;
    if (isDarkMode) {
        rend->CreateSolidColorBrush(D2D1::ColorF(0.20f, 0.20f, 0.20f, 0.78f), &popupBg);
        rend->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f), &popupText);
    } else {
        rend->CreateSolidColorBrush(D2D1::ColorF(0.93f, 0.93f, 0.93f, 0.90f), &popupBg);
        rend->CreateSolidColorBrush(D2D1::ColorF(0.0f, 0.0f, 0.0f, 1.0f), &popupText);
    }
    if (popupBg) rend->FillRoundedRectangle(D2D1::RoundedRect(popupRect, 10.0f, 10.0f), popupBg);
    IDWriteTextFormat* drawFmt = fmt ? fmt : popupTextFormat;
    if (drawFmt && popupText) {
        D2D1_RECT_F textRect = D2D1::RectF(popupRect.left + 12.0f, popupRect.top, popupRect.right - 12.0f, popupRect.bottom);
        rend->DrawText(zoomPopupText.c_str(), static_cast<UINT32>(zoomPopupText.size()), drawFmt, textRect, popupText, D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }
    if (fmt) fmt->Release();
    if (popupBg) popupBg->Release();
    if (popupText) popupText->Release();
}

void layoutCommandPalette() {
    RECT rc{}; GetClientRect(hwnd,&rc);
    float w=rc.right/dpiScaleX, h=rc.bottom/dpiScaleY;
    paletteWidth=std::max(1.0f,std::min(560.0f,w-32)); paletteLeft=(w-paletteWidth)/2;
    paletteTop=std::min(16.0f,h*0.05f);
    paletteRows=static_cast<size_t>(std::clamp((h-paletteTop-72)/34,1.0f,8.0f));
}
void ensurePaletteSymbolsLoadedWin() {
    if (paletteSymbolsLoaded) return;
    paletteSymbolsLoaded = true;
    commandPalette.symbols = MiuCore::extractPaletteSymbols(pt, WToUTF8(currentExtension));
}
void updatePaletteQuery() {
    std::string q = WToUTF8(paletteWide(paletteInput.display()));
    std::string_view sv(q);
    while (!sv.empty() && sv.front() == ' ') sv.remove_prefix(1);
    if (!sv.empty() && sv.front() == '@') {
        ensurePaletteSymbolsLoadedWin();
    }
    commandPalette.search(q, paletteJapanese());
    paletteCaretVisible=true; InvalidateRect(hwnd,nullptr,FALSE);
}
void cancelPaletteComposition() {
    if (!paletteInput.composing) return;
    HIMC context=ImmGetContext(hwnd);
    if (context) { ImmNotifyIME(context,NI_COMPOSITIONSTR,CPS_CANCEL,0); ImmReleaseContext(hwnd,context); }
    paletteInput.cancelComposition(); updatePaletteQuery();
}
void closeCommandPalette(bool restoreFocus=true) {
    if (!paletteOpen) return;
    cancelPaletteComposition(); paletteOpen=false; paletteDragging=false; paletteHighSurrogate=0;
    if (GetCapture()==hwnd) ReleaseCapture();
    KillTimer(hwnd,57); DestroyCaret(); updatePreviewBounds();
    if (restoreFocus) SetFocus(hwnd);
    InvalidateRect(hwnd,nullptr,FALSE);
}
void paletteEnterSubMode(std::u16string_view prefix) {
    cancelPaletteComposition();
    paletteInput = {};
    paletteInput.replace(prefix);
    paletteScroll = 0;
    paletteHighSurrogate = 0;
    updatePaletteQuery();
}
void openCommandPalette(std::u16string_view initialQuery = {}) {
    if (paletteOpen) {
        if (!initialQuery.empty()) {
            paletteEnterSubMode(initialQuery);
            return;
        }
        closeCommandPalette();
        return;
    }
    if (!imeComp.empty()) {
        HIMC context = ImmGetContext(hwnd);
        if (context) { ImmNotifyIME(context, NI_COMPOSITIONSTR, CPS_COMPLETE, 0); ImmReleaseContext(hwnd, context); }
    }
    showHelpPopup = false;
    commandPalette.available = MiuCore::NeedsDesktopWindow | MiuCore::NeedsDesktopFileManager;
    if (!undo.undoStack.empty()) commandPalette.available |= MiuCore::NeedsUndo;
    if (!undo.redoStack.empty()) commandPalette.available |= MiuCore::NeedsRedo;
    bool hasSel = false;
    for (const auto& c : cursors) if (c.hasSelection()) { hasSel = true; break; }
    if (hasSel) commandPalette.available |= MiuCore::NeedsSelection;
    if (hasSel || cursors.size() > 1) commandPalette.available |= MiuCore::NeedsMultiCursor;
    if (!currentFilePath.empty()) commandPalette.available |= MiuCore::NeedsFileOnDisk;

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
    paletteSymbolsLoaded = false;
    commandPalette.symbols.clear();
    paletteInput={}; paletteScroll=0; paletteHighSurrogate=0;
    if (!initialQuery.empty()) paletteInput.replace(initialQuery);
    paletteOpen=true;
    updatePaletteQuery();
    layoutCommandPalette(); updatePreviewBounds(); SetFocus(hwnd);
    GetCursorPos(&paletteLastMouse); ScreenToClient(hwnd,&paletteLastMouse);
    // Hidden OS caret anchors IMM; the visible caret is rendered by Direct2D.
    CreateCaret(hwnd,nullptr,1,std::max(1,static_cast<int>(20*dpiScaleY)));
    UINT blink=GetCaretBlinkTime(); paletteCaretVisible=true;
    if (blink!=INFINITE) SetTimer(hwnd,57,std::max(100u,blink),nullptr);
    InvalidateRect(hwnd,nullptr,FALSE);
}
IDWriteTextLayout* paletteQueryLayout(const std::wstring& text) {
    if (!dwFactory) return nullptr;
    IDWriteTextFormat* format=nullptr; IDWriteTextLayout* layout=nullptr;
    if (SUCCEEDED(dwFactory->CreateTextFormat(L"Segoe UI",nullptr,DWRITE_FONT_WEIGHT_NORMAL,DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,16,L"",&format))) {
        format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        dwFactory->CreateTextLayout(text.c_str(),static_cast<UINT32>(text.size()),format,8192,28,&layout);
        format->Release();
    }
    return layout;
}
void paletteSetClipboardUnicode(const std::wstring& wtext) {
    if (!hwnd || !OpenClipboard(hwnd)) return;
    HGLOBAL data = GlobalAlloc(GMEM_MOVEABLE, (wtext.size() + 1) * sizeof(wchar_t));
    if (data) {
        void* target = GlobalLock(data);
        if (target) {
            memcpy(target, wtext.c_str(), (wtext.size() + 1) * sizeof(wchar_t));
            GlobalUnlock(data);
            if (EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, data)) data = nullptr;
        }
        if (data) GlobalFree(data);
    }
    CloseClipboard();
}
void paletteClipboard(bool paste,bool cut=false) {
    if (!OpenClipboard(hwnd)) return;
    if (paste) {
        HANDLE data=GetClipboardData(CF_UNICODETEXT);
        if (data) {
            auto* text=static_cast<const wchar_t*>(GlobalLock(data));
            if (text) {
                size_t length=wcsnlen(text,std::min(size_t{4096},GlobalSize(data)/sizeof(wchar_t)));
                paletteInput.replace(std::u16string(text,text+length)); GlobalUnlock(data);
            }
        }
    } else if (paletteInput.start()!=paletteInput.end()) {
        auto text=paletteWide(paletteInput.value.text.substr(paletteInput.start(),paletteInput.end()-paletteInput.start()));
        HGLOBAL data=GlobalAlloc(GMEM_MOVEABLE,(text.size()+1)*sizeof(wchar_t));
        if (data) {
            void* target=GlobalLock(data);
            if (target) {
                memcpy(target,text.c_str(),(text.size()+1)*sizeof(wchar_t)); GlobalUnlock(data);
                if (EmptyClipboard() && SetClipboardData(CF_UNICODETEXT,data)) {
                    if (cut) paletteInput.replace(u""); data=nullptr;
                }
            }
            if (data) GlobalFree(data);
        }
    }
    CloseClipboard(); updatePaletteQuery();
}
void paletteKey(WPARAM key) {
    if (paletteInput.composing || key==VK_PROCESSKEY) return;
    bool ctrl=(GetKeyState(VK_CONTROL)&0x8000)!=0, shift=(GetKeyState(VK_SHIFT)&0x8000)!=0;
    if (key==VK_ESCAPE || (key=='P' && ctrl && shift)) { closeCommandPalette(); return; }
    if (key=='O' && ctrl && shift) { paletteEnterSubMode(u"@"); return; }
    if (key==VK_RETURN) { executePaletteSelection(); return; }
    if (key==VK_UP || key==VK_DOWN || key==VK_PRIOR || key==VK_NEXT) {
        commandPalette.move(key==VK_UP ? -1 : key==VK_DOWN ? 1 : key==VK_PRIOR ? -static_cast<int>(paletteRows) : static_cast<int>(paletteRows));
    } else {
        if (ctrl && key=='A') paletteInput.selectAll();
        else if ((ctrl && key=='C') || (ctrl && key==VK_INSERT)) { paletteClipboard(false); return; }
        else if ((ctrl && key=='X') || (shift && key==VK_DELETE)) { paletteClipboard(false,true); return; }
        else if ((ctrl && key=='V') || (shift && key==VK_INSERT)) { paletteClipboard(true); return; }
        else if (ctrl && (key=='Z' || key=='Y')) paletteInput.undo(key=='Y' || shift);
        else if (key==VK_LEFT || key==VK_RIGHT) paletteInput.move(key==VK_RIGHT,shift,ctrl);
        else if (key==VK_HOME || key==VK_END) paletteInput.select(key==VK_HOME ? 0 : paletteInput.value.text.size(),shift);
        else if (key==VK_BACK || key==VK_DELETE) paletteInput.erase(key==VK_DELETE,ctrl);
        else return;
        updatePaletteQuery();
    }
    paletteCaretVisible=true; InvalidateRect(hwnd,nullptr,FALSE);
}
void paletteCharacter(wchar_t c) {
    if (paletteInput.composing || c<32 || c==127 || ((GetKeyState(VK_CONTROL)&0x8000) && !(GetKeyState(VK_MENU)&0x8000))) return;
    if (MiuCore::PaletteInput::high(c)) { paletteHighSurrogate=c; return; }
    std::u16string text;
    if (MiuCore::PaletteInput::low(c)) { if (paletteHighSurrogate) text+=paletteHighSurrogate; else return; }
    paletteHighSurrogate=0; text+=c; paletteInput.replace(text); updatePaletteQuery();
}
void paletteIme(LPARAM flags) {
    HIMC context=ImmGetContext(hwnd); if (!context) return;
    auto read=[&](DWORD kind) {
        LONG bytes=ImmGetCompositionStringW(context,kind,nullptr,0); std::u16string text;
        if (bytes>0 && bytes<=65536 && bytes%2==0) {
            text.resize(static_cast<size_t>(bytes)/2);
            LONG got=ImmGetCompositionStringW(context,kind,text.data(),bytes);
            if (got<0) text.clear(); else text.resize(std::min(text.size(),static_cast<size_t>(got)/2));
        }
        return text;
    };
    if (flags&GCS_RESULTSTR) paletteInput.commitComposition(read(GCS_RESULTSTR));
    if (flags&GCS_COMPSTR) { paletteInput.composing=true; paletteInput.composition=read(GCS_COMPSTR); }
    if (flags&GCS_CURSORPOS) paletteInput.compositionCursor=static_cast<size_t>(std::max(0L,ImmGetCompositionStringW(context,GCS_CURSORPOS,nullptr,0)));
    ImmReleaseContext(hwnd,context); updatePaletteQuery();
}
size_t paletteHit(float x) {
    auto* layout=paletteQueryLayout(paletteWide(paletteInput.value.text)); if (!layout) return 0;
    BOOL trailing=FALSE,inside=FALSE; DWRITE_HIT_TEST_METRICS hit{};
    layout->HitTestPoint(x-paletteLeft-16+paletteScroll,12,&trailing,&inside,&hit);
    layout->Release(); return paletteInput.boundary(hit.textPosition+(trailing ? hit.length : 0));
}
void paletteMouse(float x,float y,UINT msg) {
    if (msg==WM_MOUSEMOVE) {
        POINT point{static_cast<LONG>(std::lround(x*dpiScaleX)),static_cast<LONG>(std::lround(y*dpiScaleY))};
        if (point.x==paletteLastMouse.x && point.y==paletteLastMouse.y) return;
        paletteLastMouse=point;
    }
    bool down=msg==WM_LBUTTONDOWN || msg==WM_LBUTTONDBLCLK;
    if (msg==WM_LBUTTONUP) { paletteDragging=false; if (GetCapture()==hwnd) ReleaseCapture(); return; }
    if (paletteDragging && msg==WM_MOUSEMOVE) {
        paletteInput.select(paletteHit(x),true); paletteCaretVisible=true; InvalidateRect(hwnd,nullptr,FALSE); return;
    }
    size_t rows=std::min(paletteRows,commandPalette.count);
    bool inside=x>=paletteLeft && x<=paletteLeft+paletteWidth && y>=paletteTop && y<paletteTop+60+std::max(size_t{1},rows)*34;
    if (!inside) { if (down) closeCommandPalette(); return; }
    if (y<paletteTop+50) {
        if (down) {
            cancelPaletteComposition(); paletteInput.select(paletteHit(x),(GetKeyState(VK_SHIFT)&0x8000)!=0);
            if (msg==WM_LBUTTONDBLCLK) {
                size_t pos=paletteInput.value.head; paletteInput.select(paletteInput.word(pos,false)); paletteInput.select(paletteInput.word(pos,true),true);
            } else { paletteDragging=true; SetCapture(hwnd); }
            paletteCaretVisible=true; InvalidateRect(hwnd,nullptr,FALSE);
        }
        return;
    }
    if (y>=paletteTop+54 && rows && !paletteInput.composing) {
        size_t index=commandPalette.firstVisible(paletteRows)+static_cast<size_t>((y-paletteTop-54)/34);
        if (index<commandPalette.count) {
            commandPalette.selected=index; InvalidateRect(hwnd,nullptr,FALSE);
            if (down) executePaletteSelection();
        }
    }
}

bool paletteReopenWithEncoding(MiuEncoding targetEnc, UINT targetCp) {
    if (currentFilePath.empty()) return false;
    if (!checkUnsavedChanges()) return false;
    std::unique_ptr<MappedFile> newMap(new MappedFile());
    if (!newMap->open(currentFilePath.c_str())) return false;

    rollbackPadding();
    fileMap = std::move(newMap);
    convertedBuffer.clear();
    const char* ptr = fileMap->ptr;
    size_t size = fileMap->size;

    if (targetEnc == ENC_UTF16LE) {
        convertedBuffer = Utf16ToUtf8(ptr, size, false);
        pt.initFromFile(convertedBuffer.data(), convertedBuffer.size());
        detectNewlineStyle(convertedBuffer.data(), convertedBuffer.size());
    } else if (targetEnc == ENC_UTF16BE) {
        convertedBuffer = Utf16ToUtf8(ptr, size, true);
        pt.initFromFile(convertedBuffer.data(), convertedBuffer.size());
        detectNewlineStyle(convertedBuffer.data(), convertedBuffer.size());
    } else if (targetEnc == ENC_LOCAL) {
        convertedBuffer = LocalToUtf8(ptr, size, targetCp);
        pt.initFromFile(convertedBuffer.data(), convertedBuffer.size());
        detectNewlineStyle(convertedBuffer.data(), convertedBuffer.size());
    } else {
        if (size >= 3 && (unsigned char)ptr[0] == 0xEF && (unsigned char)ptr[1] == 0xBB && (unsigned char)ptr[2] == 0xBF) {
            targetEnc = ENC_UTF8_BOM;
            ptr += 3;
            size -= 3;
        }
        if (!IsValidUtf8(ptr, size)) {
            convertedBuffer = SanitizeUtf8(ptr, size);
            pt.initFromFile(convertedBuffer.data(), convertedBuffer.size());
            detectNewlineStyle(convertedBuffer.data(), convertedBuffer.size());
        } else {
            pt.initFromFile(ptr, size);
            detectNewlineStyle(ptr, size);
        }
    }

    currentEncoding = targetEnc;
    currentCodePage = targetCp;
    resetUndoState();
    pendingPadding.ops.clear();
    pendingPadding.beforeCursors.clear();
    pendingPadding.afterCursors.clear();
    clearEmmetTabstops();
    isRectSelecting = false;
    lastWriteTime = fileMap->ftWrite;
    rebuildLineStarts();
    size_t head = cursors.empty() ? 0 : std::min(cursors.back().head, pt.length());
    while (head > 0 && head < pt.length() && ((unsigned char)pt.charAt(head) & 0xC0) == 0x80) --head;
    cursors.assign(1, Cursor{head, head, getXFromPos(head)});
    ensureCaretVisible();
    updateScrollBars();
    updateTitleBar();
    if (showPreview) updatePreviewContent();
    InvalidateRect(hwnd, nullptr, FALSE);
    return true;
}

bool paletteExportPreviewHtml() {
    static constexpr size_t PREVIEW_MAX_BYTES = 524288;
    std::string raw = pt.getRange(0, std::min(pt.length(), PREVIEW_MAX_BYTES + 1));
    auto pr = MiuPreview::renderPreview(raw, WToUTF8(currentExtension), isDarkMode, "", currentFilePath.empty());
    std::string exportHtml = MiuCore::makeStandaloneExportHtml(pr.fullHtml);

    std::vector<wchar_t> fileBuf(32768, L'\0');
    std::wstring initialDir;
    std::wstring defaultName = L"Preview.html";
    if (!currentFilePath.empty()) {
        size_t sl = currentFilePath.find_last_of(L"\\/");
        std::wstring base = (sl == std::wstring::npos) ? currentFilePath : currentFilePath.substr(sl + 1);
        if (sl != std::wstring::npos) {
            initialDir = (sl == 2 && currentFilePath[1] == L':') ? currentFilePath.substr(0, 3) : currentFilePath.substr(0, sl);
        }
        size_t dot = base.find_last_of(L'.');
        if (dot != std::wstring::npos && dot > 0) base = base.substr(0, dot);
        if (!base.empty()) defaultName = base + L".html";
    }
    wcsncpy_s(fileBuf.data(), fileBuf.size(), defaultName.c_str(), _TRUNCATE);

    OPENFILENAMEW o{};
    o.lStructSize = sizeof(o);
    o.hwndOwner = (s_activeModalHwnd && IsWindow(s_activeModalHwnd)) ? s_activeModalHwnd : hwnd;
    o.lpstrFile = fileBuf.data();
    o.nMaxFile = static_cast<DWORD>(fileBuf.size());
    o.lpstrFilter = L"HTML Files (*.html)\0*.html\0All Files (*.*)\0*.*\0";
    o.lpstrDefExt = L"html";
    o.nFilterIndex = 1;
    o.Flags = OFN_PATHMUSTEXIST | OFN_OVERWRITEPROMPT;
    if (!initialDir.empty()) o.lpstrInitialDir = initialDir.c_str();

    BOOL picked = FALSE;
    {
        ModalScopeGuard modalGuard(*this);
        picked = GetSaveFileNameW(&o);
    }
    if (!picked) return false;

    HANDLE hFile = CreateFileW(fileBuf.data(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    BOOL ok = exportHtml.empty() ? TRUE : WriteFile(hFile, exportHtml.data(), static_cast<DWORD>(exportHtml.size()), &written, nullptr);
    CloseHandle(hFile);
    return ok && written == exportHtml.size();
}

void executePaletteSelection() {
    if (paletteInput.composing) return;
    auto id = commandPalette.current();
    if (id == MiuCore::CommandId::None) return;

    using MiuCore::CommandId;
    using MiuCore::PaletteLineOp;
    using MiuCore::PaletteTextOp;

    if (commandPalette.mode == MiuCore::PaletteMode::Commands) {
        if (id == CommandId::ChangeLanguageMode) { paletteEnterSubMode(u"lang:"); return; }
        if (id == CommandId::GoToSymbol) { paletteEnterSubMode(u"@"); return; }
    }

    const int aux = commandPalette.currentAuxArg();
    const bool ja = paletteJapanese();
    closeCommandPalette();

    auto markUndoBranchIfNeeded = [&]() {
        if (undo.undoStack.size() < savedUndoIndex) savedUndoUnreachable = true;
    };

    auto finishBufferEdit = [&]() {
        rebuildLineStarts();
        for (auto& c : cursors) c.desiredX = getXFromPos(c.head);
        paletteSymbolsLoaded = false;
        updateDirtyFlag();
        updateScrollBars();
        ensureCaretVisible();
        if (showPreview) updatePreviewContent();
    };

    auto applyLineBlock = [&](PaletteLineOp op) {
        rollbackPadding(); isRectSelecting = false; clearEmmetTabstops();
        if (lineStarts.empty()) rebuildLineStarts();
        markUndoBranchIfNeeded();
        if (MiuCore::applyPaletteLineBlockOp(pt, cursors, undo, lineStarts, op, newlineStr)) {
            finishBufferEdit();
        }
    };

    auto applyTextOp = [&](PaletteTextOp op, bool wholeDocFallback) {
        rollbackPadding(); isRectSelecting = false; clearEmmetTabstops();
        MiuCore::PaletteTransformResult st;
        markUndoBranchIfNeeded();
        if (MiuCore::applyPaletteTextOp(pt, cursors, undo, op, wholeDocFallback, newlineStr, &st)) {
            finishBufferEdit();
        } else if (!st.ok) {
            showToast(UTF8ToW(ja ? st.errorJa : st.errorEn), 1800);
            MessageBeep(MB_ICONWARNING);
        }
    };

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
    case CommandId::GoToLine: if (aux > 0) gotoLine(aux); else showGoToDialog(); break;
    case CommandId::WordWrap:
        rollbackPadding(); isRectSelecting = false; wordWrapEnabled = !wordWrapEnabled;
        if (wordWrapEnabled) hScrollPos = 0; else vScrollSubLine = 0;
        ensureCaretVisible(); updateScrollBars();
        showToast(wordWrapEnabled ? L"Wrap: ON" : L"Wrap: OFF", 1200);
        break;
    case CommandId::Preview: togglePreview(); break;
    case CommandId::Comment: toggleComment(); break;
    case CommandId::Uppercase: convertCase(true); break;
    case CommandId::Lowercase: convertCase(false); break;
    case CommandId::JoinLines:
    case CommandId::TrimWhitespace:
        rollbackPadding(); isRectSelecting = false; clearEmmetTabstops();
        if (lineStarts.empty()) rebuildLineStarts();
        markUndoBranchIfNeeded();
        if (MiuCore::applyPaletteLineTransform(pt, cursors, undo, lineStarts, id == CommandId::JoinLines)) {
            finishBufferEdit();
        }
        break;
    case CommandId::ZoomIn: updateFont(currentFontSize * 1.1f); break;
    case CommandId::ZoomOut: updateFont(currentFontSize * 0.9f); break;
    case CommandId::ZoomReset: updateFont(21); break;
    case CommandId::Help: showHelpPopup = true; updatePreviewBounds(); break;

    // Newly exposed internal editor actions (25..48)
    case CommandId::DeleteLine: deleteLines(); break;
    case CommandId::DuplicateLineUp: duplicateLines(true); break;
    case CommandId::DuplicateLineDown: duplicateLines(false); break;
    case CommandId::MoveLineUp: moveLines(true); break;
    case CommandId::MoveLineDown: moveLines(false); break;
    case CommandId::IndentLine: indentLines(true); break;
    case CommandId::OutdentLine: unindentLines(); break;
    case CommandId::EmmetExpand:
        if (!tryExpandEmmet()) {
            showToast(ja ? L"\u5c55\u958b\u3067\u304d\u308b Emmet \u8a18\u6cd5\u304c\u3042\u308a\u307e\u305b\u3093" : L"No Emmet abbreviation", 1400);
        }
        break;
    case CommandId::SelectNextOccurrence: selectNextOccurrence(); break;
    case CommandId::AddCursorAbove: addCursor(true); break;
    case CommandId::AddCursorBelow: addCursor(false); break;
    case CommandId::SelectLine:
        if (!cursors.empty()) selectLineAt(cursors.back().head, false);
        break;
    case CommandId::SelectWord:
        if (!cursors.empty()) selectWordAt(cursors.back().head, false);
        break;
    case CommandId::SingleCursor:
        rollbackPadding();
        isRectSelecting = false;
        clearEmmetTabstops();
        if (!cursors.empty()) {
            size_t head = cursors.back().head;
            cursors.assign(1, Cursor{head, head, getXFromPos(head)});
            ensureCaretVisible();
        }
        break;
    case CommandId::GoToBracket: jumpToMatchingBracket(); break;
    case CommandId::GoToTop: jumpToFileEdge(true, false); break;
    case CommandId::GoToBottom: jumpToFileEdge(false, false); break;
    case CommandId::FindNext:
    case CommandId::FindPrevious: {
        if (searchQuery.empty() && !cursors.empty() && cursors.back().hasSelection()) {
            searchQuery = pt.getRange(cursors.back().start(), cursors.back().end() - cursors.back().start());
        }
        if (!searchQuery.empty()) findNext(id == CommandId::FindNext);
        else showFindDialog(false);
        break;
    }
    case CommandId::ToggleAlwaysOnTop: toggleAlwaysOnTop(); break;
    case CommandId::ToggleFullScreen: toggleFullScreen(); break;
    case CommandId::ToggleOverwriteMode:
        isOverwriteMode = !isOverwriteMode;
        showToast(isOverwriteMode ? (ja ? L"\u4e0a\u66f8\u304d\u30e2\u30fc\u30c9" : L"Mode: Overwrite")
                                  : (ja ? L"\u633f\u5165\u30e2\u30fc\u30c9" : L"Mode: Insert"), 1300);
        break;
    case CommandId::ReloadFromDisk:
        if (!currentFilePath.empty() && checkUnsavedChanges()) {
            if (openFileFromPath(currentFilePath, false)) {
                showToast(ja ? L"\u518d\u8aad\u307f\u8fbc\u307f\u3057\u307e\u3057\u305f" : L"Reloaded", 1400);
            }
        }
        break;
    case CommandId::ClearRecentFiles:
        saveRecentFiles({});
        updateJumpList();
        if (hwnd) updateSystemMenu(hwnd);
        showToast(ja ? L"\u5c65\u6b74\u3092\u6d88\u53bb\u3057\u307e\u3057\u305f" : L"Cleared Recent Files", 1400);
        break;

    // Line sorting, deduplication & organization (49..56)
    case CommandId::SortLinesAsc: applyLineBlock(PaletteLineOp::SortAsc); break;
    case CommandId::SortLinesDesc: applyLineBlock(PaletteLineOp::SortDesc); break;
    case CommandId::SortLinesNatural: applyLineBlock(PaletteLineOp::SortNatural); break;
    case CommandId::UniqueLines: applyLineBlock(PaletteLineOp::Unique); break;
    case CommandId::DeleteEmptyLines: applyLineBlock(PaletteLineOp::DeleteEmpty); break;
    case CommandId::CollapseBlankLines: applyLineBlock(PaletteLineOp::CollapseBlank); break;
    case CommandId::ReverseLines: applyLineBlock(PaletteLineOp::Reverse); break;
    case CommandId::InsertLineNumbers: applyLineBlock(PaletteLineOp::InsertLineNumbers); break;

    // Case, width, indentation & Markdown blocks (57..66)
    case CommandId::TitleCase: applyTextOp(PaletteTextOp::TitleCase, false); break;
    case CommandId::SnakeCase: applyTextOp(PaletteTextOp::SnakeCase, false); break;
    case CommandId::CamelCase: applyTextOp(PaletteTextOp::CamelCase, false); break;
    case CommandId::KebabCase: applyTextOp(PaletteTextOp::KebabCase, false); break;
    case CommandId::FullwidthToHalfwidth: applyTextOp(PaletteTextOp::FullwidthToHalfwidth, true); break;
    case CommandId::HalfwidthToFullwidth: applyTextOp(PaletteTextOp::HalfwidthToFullwidth, true); break;
    case CommandId::TabsToSpaces: applyLineBlock(PaletteLineOp::TabsToSpaces); break;
    case CommandId::SpacesToTabs: applyLineBlock(PaletteLineOp::SpacesToTabs); break;
    case CommandId::QuoteLines: applyLineBlock(PaletteLineOp::QuoteToggle); break;
    case CommandId::WrapCodeFence: applyLineBlock(PaletteLineOp::WrapCodeFence); break;

    // Sub-modes (67..68)
    case CommandId::ChangeLanguageMode: {
        if (aux > 0 && static_cast<size_t>(aux - 1) < MiuCore::languageCount) {
            const auto& lg = MiuCore::languageCatalog[static_cast<size_t>(aux - 1)];
            loadSyntaxForExtension(UTF8ToW(lg.ext));
            updateSyntaxBrushes();
            paletteSymbolsLoaded = false;
            if (showPreview) updatePreviewContent();
            std::string msg = std::string("Language: ") + (ja ? lg.japanese : lg.name);
            showToast(UTF8ToW(msg), 1400);
        }
        break;
    }
    case CommandId::GoToSymbol:
        if (aux > 0) gotoLine(aux);
        break;

    // Line endings & encodings (69..78)
    case CommandId::LineEndingLF:
    case CommandId::LineEndingCRLF:
    case CommandId::LineEndingCR: {
        const char* targetEol = (id == CommandId::LineEndingCRLF) ? "\r\n"
                              : (id == CommandId::LineEndingCR)   ? "\r" : "\n";
        const wchar_t* eolLabel = (id == CommandId::LineEndingCRLF) ? L"EOL: CRLF"
                                : (id == CommandId::LineEndingCR)   ? L"EOL: CR" : L"EOL: LF";
        rollbackPadding(); isRectSelecting = false; clearEmmetTabstops();
        markUndoBranchIfNeeded();
        if (MiuCore::applyPaletteLineEnding(pt, cursors, undo, newlineStr, targetEol)) {
            finishBufferEdit();
        }
        updateTitleBar();
        showToast(eolLabel, 1300);
        break;
    }
    case CommandId::EncodingUtf8:
        currentEncoding = ENC_UTF8_NOBOM; currentCodePage = CP_UTF8;
        savedUndoUnreachable = true; isDirty = true; updateTitleBar();
        showToast(L"Encoding: UTF-8", 1400);
        break;
    case CommandId::EncodingUtf8Bom:
        currentEncoding = ENC_UTF8_BOM; currentCodePage = CP_UTF8;
        savedUndoUnreachable = true; isDirty = true; updateTitleBar();
        showToast(L"Encoding: UTF-8 BOM", 1400);
        break;
    case CommandId::EncodingUtf16LE:
        currentEncoding = ENC_UTF16LE; currentCodePage = CP_UTF8;
        savedUndoUnreachable = true; isDirty = true; updateTitleBar();
        showToast(L"Encoding: UTF-16 LE", 1400);
        break;
    case CommandId::EncodingUtf16BE:
        currentEncoding = ENC_UTF16BE; currentCodePage = CP_UTF8;
        savedUndoUnreachable = true; isDirty = true; updateTitleBar();
        showToast(L"Encoding: UTF-16 BE", 1400);
        break;
    case CommandId::EncodingShiftJis:
        currentEncoding = ENC_LOCAL; currentCodePage = 932;
        savedUndoUnreachable = true; isDirty = true; updateTitleBar();
        showToast(L"Encoding: Shift_JIS", 1400);
        break;
    case CommandId::ReopenWithUtf8:
        if (paletteReopenWithEncoding(ENC_UTF8_NOBOM, CP_UTF8)) {
            showToast(ja ? L"UTF-8 \u3067\u518d\u8aad\u307f\u8fbc\u307f\u3057\u307e\u3057\u305f" : L"Reopened: UTF-8", 1500);
        }
        break;
    case CommandId::ReopenWithShiftJis:
        if (paletteReopenWithEncoding(ENC_LOCAL, 932)) {
            showToast(ja ? L"Shift_JIS \u3067\u518d\u8aad\u307f\u8fbc\u307f\u3057\u307e\u3057\u305f" : L"Reopened: Shift_JIS", 1500);
        }
        break;

    // Developer utilities, generators, stats, path, theme & preview export (79..96)
    case CommandId::JsonFormat: applyTextOp(PaletteTextOp::JsonFormat, true); break;
    case CommandId::JsonMinify: applyTextOp(PaletteTextOp::JsonMinify, true); break;
    case CommandId::Base64Encode: applyTextOp(PaletteTextOp::Base64Encode, false); break;
    case CommandId::Base64Decode: applyTextOp(PaletteTextOp::Base64Decode, false); break;
    case CommandId::UrlEncode: applyTextOp(PaletteTextOp::UrlEncode, false); break;
    case CommandId::UrlDecode: applyTextOp(PaletteTextOp::UrlDecode, false); break;
    case CommandId::HtmlEscape: applyTextOp(PaletteTextOp::HtmlEscape, false); break;
    case CommandId::HtmlUnescape: applyTextOp(PaletteTextOp::HtmlUnescape, false); break;
    case CommandId::InsertTimestamp:
        rollbackPadding(); isRectSelecting = false; clearEmmetTabstops();
        markUndoBranchIfNeeded();
        if (MiuCore::applyPaletteGeneratedInsert(pt, cursors, undo, []() { return MiuCore::formatLocalTimestamp(false); })) {
            finishBufferEdit();
        }
        break;
    case CommandId::InsertIsoTimestamp:
        rollbackPadding(); isRectSelecting = false; clearEmmetTabstops();
        markUndoBranchIfNeeded();
        if (MiuCore::applyPaletteGeneratedInsert(pt, cursors, undo, []() { return MiuCore::formatLocalTimestamp(true); })) {
            finishBufferEdit();
        }
        break;
    case CommandId::InsertUuid:
        rollbackPadding(); isRectSelecting = false; clearEmmetTabstops();
        markUndoBranchIfNeeded();
        if (MiuCore::applyPaletteGeneratedInsert(pt, cursors, undo, []() { return MiuCore::generateUuidV4(); })) {
            finishBufferEdit();
        }
        break;
    case CommandId::DocumentStats: {
        if (lineStarts.empty()) rebuildLineStarts();
        auto stats = MiuCore::computeDocumentStats(pt, cursors, lineStarts.size());
        showToast(UTF8ToW(stats.format(ja)), 2800);
        break;
    }
    case CommandId::CopyFilePath: {
        std::wstring pathStr = currentFilePath.empty() ? L"Untitled" : currentFilePath;
        paletteSetClipboardUnicode(pathStr);
        showToast(ja ? L"\u30d1\u30b9\u3092\u30b3\u30d4\u30fc\u3057\u307e\u3057\u305f" : L"Copied Path", 1400);
        break;
    }
    case CommandId::RevealInFolder:
        if (!currentFilePath.empty()) {
            PIDLIST_ABSOLUTE pidl = ILCreateFromPathW(currentFilePath.c_str());
            if (pidl) {
                SHOpenFolderAndSelectItems(pidl, 0, nullptr, 0);
                ILFree(pidl);
            }
        }
        break;
    case CommandId::ToggleTheme:
        forceTheme = isDarkMode ? 1 : 2;
        updateThemeColors();
        if (showPreview) updatePreviewContent();
        showToast(isDarkMode ? (ja ? L"\u30c6\u30fc\u30de: \u30c0\u30fc\u30af" : L"Theme: Dark")
                             : (ja ? L"\u30c6\u30fc\u30de: \u30e9\u30a4\u30c8" : L"Theme: Light"), 1400);
        break;
    case CommandId::ThemeSystem:
        forceTheme = 0;
        updateThemeColors();
        if (showPreview) updatePreviewContent();
        showToast(ja ? L"\u30c6\u30fc\u30de: OS\u9023\u52d5" : L"Theme: System", 1400);
        break;
    case CommandId::ExportPreviewHtml:
        if (paletteExportPreviewHtml()) {
            showToast(ja ? L"HTML\u3092\u66f8\u304d\u51fa\u3057\u307e\u3057\u305f" : L"Exported HTML", 1500);
        }
        break;
    case CommandId::CopyPreviewSvg: {
        static constexpr size_t PREVIEW_MAX_BYTES = 524288;
        std::string raw = pt.getRange(0, std::min(pt.length(), PREVIEW_MAX_BYTES + 1));
        auto pr = MiuPreview::renderPreview(raw, WToUTF8(currentExtension), isDarkMode, "", currentFilePath.empty());
        std::string svg = MiuCore::extractPreviewSvg(pr.fullHtml, raw);
        if (!svg.empty()) {
            paletteSetClipboardUnicode(UTF8ToW(svg));
            showToast(ja ? L"SVG\u3092\u30b3\u30d4\u30fc\u3057\u307e\u3057\u305f" : L"Copied SVG", 1500);
        } else {
            showToast(ja ? L"\u30d7\u30ec\u30d3\u30e5\u30fc\u306bSVG\u304c\u3042\u308a\u307e\u305b\u3093" : L"No SVG in preview", 1600);
            MessageBeep(MB_ICONWARNING);
        }
        break;
    }
    default: return;
    }
    commandPalette.remember(id);
    InvalidateRect(hwnd, nullptr, FALSE);
}

void renderCommandPalette() {
    if (!paletteOpen || !rend || !dwFactory) return;
    layoutCommandPalette();
    ID2D1SolidColorBrush* brush=nullptr; IDWriteTextFormat* format=nullptr;
    if (FAILED(rend->CreateSolidColorBrush(D2D1::ColorF(0.0f,0.0f,0.0f,0.0f),&brush))) return;
    if (FAILED(dwFactory->CreateTextFormat(L"Segoe UI",nullptr,DWRITE_FONT_WEIGHT_NORMAL,DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,14,L"",&format))) { brush->Release(); return; }
    format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    // Keep translucency without inheriting the editor's nearly clear acrylic.
    auto panelColor=isDarkMode ? D2D1::ColorF(0.105f,0.12f,0.14f,0.96f) : D2D1::ColorF(0.97f,0.98f,0.995f,0.96f);
    auto foreground=isDarkMode ? D2D1::ColorF(0.94f,0.95f,0.97f) : D2D1::ColorF(0.10f,0.12f,0.16f);
    auto muted=isDarkMode ? D2D1::ColorF(0.64f,0.68f,0.73f) : D2D1::ColorF(0.36f,0.40f,0.46f);
    auto accent=isDarkMode ? D2D1::ColorF(0.42f,0.73f,1.0f) : D2D1::ColorF(0.05f,0.35f,0.73f);
    const bool ja = paletteJapanese();
    size_t rows=std::min(paletteRows,commandPalette.count), first=commandPalette.firstVisible(paletteRows);
    auto rect=D2D1::RectF(paletteLeft,paletteTop,paletteLeft+paletteWidth,paletteTop+60+std::max(size_t{1},rows)*34);
    for (int i=5;i>=1;--i) {
        brush->SetColor(D2D1::ColorF(0.0f,0.0f,0.0f,0.025f));
        rend->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(rect.left-i,rect.top-i+3,rect.right+i,rect.bottom+i+3),10.0f+i,10.0f+i),brush);
    }
    brush->SetColor(panelColor); rend->FillRoundedRectangle(D2D1::RoundedRect(rect,10,10),brush);
    brush->SetColor(isDarkMode ? D2D1::ColorF(1,1,1,0.18f) : D2D1::ColorF(0,0,0,0.16f));
    rend->DrawRoundedRectangle(D2D1::RoundedRect(rect,10,10),brush,1);
    rend->DrawLine(D2D1::Point2F(rect.left+12,rect.top+48),D2D1::Point2F(rect.right-12,rect.top+48),brush,1);
    auto draw=[&](const std::wstring& text,float x,float y,float width,uint64_t mask,bool right,bool secondary) {
        IDWriteTextLayout* layout=nullptr;
        if (SUCCEEDED(dwFactory->CreateTextLayout(text.c_str(),static_cast<UINT32>(text.size()),format,std::max(1.0f,width),28,&layout))) {
            if (right) layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
            ID2D1SolidColorBrush* highlight=nullptr; rend->CreateSolidColorBrush(accent,&highlight);
            for (UINT32 i=0;i<text.size() && i<64;++i) if (mask & (uint64_t{1}<<i)) {
                if (highlight) layout->SetDrawingEffect(highlight,DWRITE_TEXT_RANGE{i,1});
                layout->SetFontWeight(DWRITE_FONT_WEIGHT_BOLD,DWRITE_TEXT_RANGE{i,1});
            }
            brush->SetColor(secondary ? muted : foreground);
            rend->DrawTextLayout(D2D1::Point2F(x,y),layout,brush,D2D1_DRAW_TEXT_OPTIONS_CLIP);
            if (highlight) highlight->Release(); layout->Release();
        }
    };
    if (!rows) {
        const wchar_t* emptyMsg = ja ? L"\u8a72\u5f53\u3059\u308b\u30b3\u30de\u30f3\u30c9\u306f\u3042\u308a\u307e\u305b\u3093" : L"No matching commands";
        if (commandPalette.mode == MiuCore::PaletteMode::Symbols) {
            emptyMsg = ja ? L"\u898b\u51fa\u3057\u30fb\u30b7\u30f3\u30dc\u30eb\u304c\u898b\u3064\u304b\u308a\u307e\u305b\u3093" : L"No headings or symbols found";
        } else if (commandPalette.mode == MiuCore::PaletteMode::Languages) {
            emptyMsg = ja ? L"\u8a72\u5f53\u3059\u308b\u8a00\u8a9e\u30e2\u30fc\u30c9\u306f\u3042\u308a\u307e\u305b\u3093" : L"No matching languages";
        } else if (commandPalette.mode == MiuCore::PaletteMode::InvalidLine) {
            emptyMsg = ja ? L"1\u4ee5\u4e0a\u306e\u884c\u756a\u53f7\u3092\u5165\u529b\u3057\u3066\u304f\u3060\u3055\u3044" : L"Enter a positive line number";
        }
        draw(emptyMsg,rect.left+16,rect.top+62,paletteWidth-32,0,false,true);
    }
    for (size_t r=0;r<rows;++r) {
        size_t idx = first + r;
        auto result=commandPalette.results[idx];
        float y=rect.top+54+static_cast<float>(r)*34;
        if (idx==commandPalette.selected) {
            auto selected=accent; selected.a=isDarkMode ? 0.19f : 0.12f; brush->SetColor(selected);
            rend->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(rect.left+6,y,rect.right-6,y+32),5,5),brush);
        }
        auto label=UTF8ToW(commandPalette.resultLabel(idx, ja));
        float badge=paletteWidth>360 ? 142.0f : 0;
        draw(label,rect.left+16,y+7,paletteWidth-32-badge,result.matchMask,false,false);
        if (badge) draw(UTF8ToW(commandPalette.resultBadge(idx, false)),rect.right-badge-16,y+7,badge,0,true,true);
    }
    auto text=paletteWide(paletteInput.display());
    auto* layout=paletteQueryLayout(text);
    if (layout) {
        float caretX=0,caretY=0; DWRITE_HIT_TEST_METRICS hit{};
        layout->HitTestTextPosition(static_cast<UINT32>(paletteInput.displayCaret()),FALSE,&caretX,&caretY,&hit);
        float width=std::max(1.0f,paletteWidth-32);
        DWRITE_TEXT_METRICS metrics{}; layout->GetMetrics(&metrics);
        paletteScroll=MiuCore::PaletteInput::scrollForCaret(paletteScroll,caretX,metrics.widthIncludingTrailingWhitespace,width);
        float x=rect.left+16-paletteScroll, y=rect.top+16;
        rend->PushAxisAlignedClip(D2D1::RectF(rect.left+16,rect.top+8,rect.right-16,rect.top+44),D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        if (!paletteInput.composing && paletteInput.start()!=paletteInput.end()) {
            DWRITE_HIT_TEST_METRICS hits[256]{}; UINT32 count=0;
            if (SUCCEEDED(layout->HitTestTextRange(static_cast<UINT32>(paletteInput.start()),static_cast<UINT32>(paletteInput.end()-paletteInput.start()),x,y,hits,256,&count))) {
                auto selected=accent; selected.a=0.32f; brush->SetColor(selected);
                for (UINT32 i=0;i<count;++i) rend->FillRectangle(D2D1::RectF(hits[i].left,hits[i].top,hits[i].left+hits[i].width,hits[i].top+hits[i].height),brush);
            }
        }
        if (paletteInput.composing && !paletteInput.composition.empty()) layout->SetUnderline(TRUE,DWRITE_TEXT_RANGE{static_cast<UINT32>(paletteInput.start()),static_cast<UINT32>(paletteInput.composition.size())});
        brush->SetColor(foreground); rend->DrawTextLayout(D2D1::Point2F(x,y),layout,brush);
        if (text.empty()) {
            auto* hint=paletteQueryLayout(ja ? L"\u30b3\u30de\u30f3\u30c9\u3092\u691c\u7d22\u2026  :\u884c\u756a\u53f7  @\u30b7\u30f3\u30dc\u30eb  lang:\u8a00\u8a9e"
                                             : L"Search commands\u2026  :line  @symbol  lang:mode");
            if (hint) { brush->SetColor(muted); rend->DrawTextLayout(D2D1::Point2F(x,y),hint,brush); hint->Release(); }
        }
        if (GetFocus()==hwnd && (paletteCaretVisible || paletteInput.composing)) {
            brush->SetColor(accent); rend->FillRectangle(D2D1::RectF(x+caretX,y,x+caretX+1.5f,y+21),brush);
        }
        rend->PopAxisAlignedClip();
        if (GetFocus()==hwnd) {
            POINT point{static_cast<LONG>((x+caretX)*dpiScaleX),static_cast<LONG>(y*dpiScaleY)};
            SetCaretPos(point.x,point.y);
            HIMC context=ImmGetContext(hwnd);
            if (context) {
                COMPOSITIONFORM form{}; form.dwStyle=CFS_POINT; form.ptCurrentPos=point; ImmSetCompositionWindow(context,&form);
                CANDIDATEFORM candidate{}; candidate.dwStyle=CFS_EXCLUDE; candidate.ptCurrentPos=point;
                candidate.rcArea={point.x,point.y,point.x+2,point.y+static_cast<LONG>(24*dpiScaleY)};
                ImmSetCandidateWindow(context,&candidate); ImmReleaseContext(hwnd,context);
            }
        }
        layout->Release();
    }
    format->Release(); brush->Release();
}
