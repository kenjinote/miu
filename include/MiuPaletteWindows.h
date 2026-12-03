// Included inside Editor. Direct2D query and candidates share the main HWND.
MiuCore::CommandPalette commandPalette;
MiuCore::PaletteInput paletteInput;
bool paletteOpen=false, paletteDragging=false, paletteCaretVisible=true;
wchar_t paletteHighSurrogate=0;
float paletteLeft=0, paletteTop=16, paletteWidth=560, paletteScroll=0;
size_t paletteRows=8;
POINT paletteLastMouse{};
bool paletteJapanese() const { return PRIMARYLANGID(GetUserDefaultUILanguage())==LANG_JAPANESE; }
static std::wstring paletteWide(std::u16string_view s) { return std::wstring(s.begin(),s.end()); }
void layoutCommandPalette() {
    RECT rc{}; GetClientRect(hwnd,&rc);
    float w=rc.right/dpiScaleX, h=rc.bottom/dpiScaleY;
    paletteWidth=std::max(1.0f,std::min(560.0f,w-32)); paletteLeft=(w-paletteWidth)/2;
    paletteTop=std::min(16.0f,h*0.05f);
    paletteRows=static_cast<size_t>(std::clamp((h-paletteTop-72)/34,1.0f,8.0f));
}
void updatePaletteQuery() {
    commandPalette.search(WToUTF8(paletteWide(paletteInput.display())));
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
void openCommandPalette() {
    if (paletteOpen) { closeCommandPalette(); return; }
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
    paletteInput={}; paletteScroll=0; paletteHighSurrogate=0;
    commandPalette.search(""); paletteOpen=true;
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
void executePaletteSelection() {
    if (paletteInput.composing) return;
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
    if (!rows) draw(paletteJapanese() ? L"\u8a72\u5f53\u3059\u308b\u30b3\u30de\u30f3\u30c9\u306f\u3042\u308a\u307e\u305b\u3093" : L"No matching commands",rect.left+16,rect.top+62,paletteWidth-32,0,false,true);
    for (size_t r=0;r<rows;++r) {
        auto result=commandPalette.results[first+r]; auto* c=MiuCore::commandDescriptor(result.id);
        float y=rect.top+54+static_cast<float>(r)*34;
        if (first+r==commandPalette.selected) {
            auto selected=accent; selected.a=isDarkMode ? 0.19f : 0.12f; brush->SetColor(selected);
            rend->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(rect.left+6,y,rect.right-6,y+32),5,5),brush);
        }
        auto label=UTF8ToW(commandPalette.label(result.id));
        if (commandPalette.mode==MiuCore::PaletteMode::Line) label+=L" "+std::to_wstring(commandPalette.line);
        float badge=paletteWidth>360 ? 142.0f : 0;
        draw(label,rect.left+16,y+7,paletteWidth-32-badge,result.matchMask,false,false);
        if (badge) draw(UTF8ToW(c->windowsShortcut),rect.right-badge-16,y+7,badge,0,true,true);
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
            auto* hint=paletteQueryLayout(paletteJapanese() ? L"\u30b3\u30de\u30f3\u30c9\u3092\u691c\u7d22\u2026  :\u884c\u756a\u53f7" : L"Search commands\u2026  :line");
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
