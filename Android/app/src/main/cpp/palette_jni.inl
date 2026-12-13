// Included in the JNI block, after UTF conversion and editor helpers.
JNIEXPORT jobjectArray JNICALL Java_jp_hack_miu_MainActivity_cmdPaletteCatalog(JNIEnv* env, jobject) {
    jclass strings = env->FindClass("java/lang/String");
    auto out = env->NewObjectArray(static_cast<jsize>(MiuCore::commandCount * 3), strings, nullptr);
    env->DeleteLocalRef(strings);
    if (!out) return nullptr;
    for (size_t i=0;i<MiuCore::commandCount;++i) {
        const auto& c = MiuCore::commandCatalog[i];
        const char* values[] = {c.androidKey,c.label,c.japanese};
        for (int j=0;j<3;++j) {
            jstring value = utf8ToJString(env,values[j]);
            env->SetObjectArrayElement(out,static_cast<jsize>(i*3+j),value); env->DeleteLocalRef(value);
        }
    }
    return out;
}

JNIEXPORT jint JNICALL Java_jp_hack_miu_MainActivity_cmdPaletteAvailability(JNIEnv*, jobject, jboolean hasDocOnDisk) {
    std::lock_guard<std::mutex> lock(g_engineMutex);
    if (!g_engine) return 0;
    drainImeQueueLocked(g_engine);
    unsigned flags = 0;
    if (!g_engine->undo.undoStack.empty()) flags |= MiuCore::NeedsUndo;
    if (!g_engine->undo.redoStack.empty()) flags |= MiuCore::NeedsRedo;
    bool hasSel = false;
    for (const auto& c : g_engine->cursors) if (c.hasSelection()) { hasSel = true; break; }
    if (hasSel) flags |= MiuCore::NeedsSelection;
    if (hasSel || g_engine->cursors.size() > 1) flags |= MiuCore::NeedsMultiCursor;
    if (hasDocOnDisk == JNI_TRUE || !g_engine->currentFilePath.empty()) flags |= MiuCore::NeedsFileOnDisk;
    return static_cast<jint>(flags);
}

JNIEXPORT jobjectArray JNICALL Java_jp_hack_miu_MainActivity_cmdPaletteExtractSymbols(JNIEnv* env, jobject) {
    std::vector<MiuCore::PaletteSymbol> syms;
    {
        std::lock_guard<std::mutex> lock(g_engineMutex);
        if (g_engine) {
            drainImeQueueLocked(g_engine);
            syms = MiuCore::extractPaletteSymbols(g_engine->pt, g_engine->currentFileExt);
        }
    }
    jclass strings = env->FindClass("java/lang/String");
    auto out = env->NewObjectArray(static_cast<jsize>(syms.size() * 3), strings, nullptr);
    env->DeleteLocalRef(strings);
    if (!out) return nullptr;
    for (size_t i = 0; i < syms.size(); ++i) {
        std::string lineStr = std::to_string(syms[i].line);
        const char* vals[] = {syms[i].label.c_str(), syms[i].kind.c_str(), lineStr.c_str()};
        for (int j = 0; j < 3; ++j) {
            jstring v = utf8ToJString(env, vals[j]);
            env->SetObjectArrayElement(out, static_cast<jsize>(i * 3 + j), v);
            env->DeleteLocalRef(v);
        }
    }
    return out;
}

JNIEXPORT jobjectArray JNICALL Java_jp_hack_miu_MainActivity_cmdPaletteSearch(
        JNIEnv* env, jobject, jstring query, jobjectArray labels, jintArray recent,
        jint available, jobjectArray symbols, jboolean japanese) {
    // Deliberately independent of g_engineMutex and the document/render thread.
    MiuCore::CommandPalette p;
    p.available = static_cast<unsigned>(available);
    const bool ja = (japanese == JNI_TRUE);
    if (labels) {
        for (jsize i = 0; i < env->GetArrayLength(labels) && i < static_cast<jsize>(MiuCore::commandCount); ++i) {
            jstring s = static_cast<jstring>(env->GetObjectArrayElement(labels, i));
            p.labels[i] = jstringToUtf8(env, s);
            env->DeleteLocalRef(s);
        }
    }
    if (symbols) {
        jsize symLen = env->GetArrayLength(symbols);
        for (jsize i = 0; i + 2 < symLen; i += 3) {
            jstring s0 = static_cast<jstring>(env->GetObjectArrayElement(symbols, i));
            jstring s1 = static_cast<jstring>(env->GetObjectArrayElement(symbols, i + 1));
            jstring s2 = static_cast<jstring>(env->GetObjectArrayElement(symbols, i + 2));
            std::string lbl = jstringToUtf8(env, s0);
            std::string knd = jstringToUtf8(env, s1);
            int ln = std::max(1, std::atoi(jstringToUtf8(env, s2).c_str()));
            env->DeleteLocalRef(s0);
            env->DeleteLocalRef(s1);
            env->DeleteLocalRef(s2);
            p.symbols.push_back({std::move(lbl), std::move(knd), ln});
        }
    }
    jint ids[10]{};
    jsize size = recent ? std::min<jsize>(10, env->GetArrayLength(recent)) : 0;
    if (size) env->GetIntArrayRegion(recent, 0, size, ids);
    for (jsize i = size; i > 0; --i) p.remember(static_cast<MiuCore::CommandId>(ids[i - 1]));
    p.search(jstringToUtf8(env, query), ja);

    jclass strings = env->FindClass("java/lang/String");
    auto out = env->NewObjectArray(static_cast<jsize>(p.count * 5), strings, nullptr);
    env->DeleteLocalRef(strings);
    if (!out) return nullptr;
    for (size_t i = 0; i < p.count; ++i) {
        auto r = p.results[i];
        std::string values[] = {
            std::to_string(static_cast<int>(r.id)),
            p.resultLabel(i, ja),
            p.resultBadge(i, false),
            std::to_string(r.matchMask),
            std::to_string(p.resultAuxArg(i))
        };
        for (int j = 0; j < 5; ++j) {
            jstring value = utf8ToJString(env, values[j]);
            env->SetObjectArrayElement(out, static_cast<jsize>(i * 5 + j), value);
            env->DeleteLocalRef(value);
        }
    }
    return out;
}

JNIEXPORT jstring JNICALL Java_jp_hack_miu_MainActivity_cmdGetStandaloneExportHtml(JNIEnv* env, jobject, jboolean isDark) {
    std::string raw;
    std::string ext;
    bool unsaved = true;
    {
        std::lock_guard<std::mutex> lock(g_engineMutex);
        if (!g_engine) return utf8ToJString(env, "");
        drainImeQueueLocked(g_engine);
        static constexpr size_t PREVIEW_MAX_BYTES = 524288;
        raw = g_engine->pt.getRange(0, std::min(g_engine->pt.length(), PREVIEW_MAX_BYTES + 1));
        ext = g_engine->currentFileExt;
        unsaved = g_engine->currentFilePath.empty();
    }
    auto pr = MiuPreview::renderPreview(raw, ext, isDark == JNI_TRUE, "", unsaved);
    std::string html = MiuCore::makeStandaloneExportHtml(pr.fullHtml);
    return utf8ToJString(env, html);
}

JNIEXPORT jstring JNICALL Java_jp_hack_miu_MainActivity_cmdExecutePaletteNative(
        JNIEnv* env, jobject, jint command, jint auxArg, jboolean japanese) {
    std::lock_guard<std::mutex> lock(g_engineMutex);
    if (!g_engine) return nullptr;
    drainImeQueueLocked(g_engine);

    using MiuCore::CommandId;
    using MiuCore::PaletteLineOp;
    using MiuCore::PaletteTextOp;
    const auto id = static_cast<CommandId>(command);
    const bool ja = (japanese == JNI_TRUE);

    auto markUndoBranchIfNeeded = [&]() {
        if (getUndoCurrentIndex(g_engine) < g_engine->savedUndoIndex) {
            g_engine->savedUndoUnreachable = true;
        }
    };

    auto finishBufferEdit = [&]() {
        rebuildLineStarts(g_engine);
        for (auto& c : g_engine->cursors) c.desiredX = getXFromPos(g_engine, c.head);
        g_engine->editEpoch++;
        updateDirtyFlag(g_engine);
        ensureCaretVisible(g_engine);
        notifyPreviewUpdateIfNeeded(g_engine);
        requestNativeRedraw(3);
    };

    auto applyLineBlock = [&](PaletteLineOp op) -> std::string {
        stopAsyncParsing(g_engine);
        g_engine->isRectSelecting = false;
        g_engine->activeEmmetSession.clear();
        if (g_engine->lineStarts.empty()) rebuildLineStarts(g_engine);
        markUndoBranchIfNeeded();
        if (MiuCore::applyPaletteLineBlockOp(g_engine->pt, g_engine->cursors, g_engine->undo, g_engine->lineStarts, op, g_engine->newlineStr)) {
            finishBufferEdit();
        }
        return "";
    };

    auto applyTextOp = [&](PaletteTextOp op, bool wholeDocFallback) -> std::string {
        stopAsyncParsing(g_engine);
        g_engine->isRectSelecting = false;
        g_engine->activeEmmetSession.clear();
        MiuCore::PaletteTransformResult st;
        markUndoBranchIfNeeded();
        if (MiuCore::applyPaletteTextOp(g_engine->pt, g_engine->cursors, g_engine->undo, op, wholeDocFallback, g_engine->newlineStr, &st)) {
            finishBufferEdit();
            return "";
        }
        if (!st.ok) {
            return std::string("TOAST:") + (ja ? st.errorJa : st.errorEn);
        }
        return "";
    };

    std::string response;

    if ((id == CommandId::GoToLine || id == CommandId::GoToSymbol) && auxArg > 0) {
        if (g_engine->lineStarts.empty()) rebuildLineStarts(g_engine);
        if (!g_engine->lineStarts.empty()) {
            size_t li = std::min(static_cast<size_t>(auxArg - 1), g_engine->lineStarts.size() - 1);
            g_engine->isRectSelecting = false;
            g_engine->activeEmmetSession.clear();
            size_t pos = g_engine->lineStarts[li];
            g_engine->cursors.assign(1, Cursor{pos, pos, getXFromPos(g_engine, pos)});
            ensureCaretVisible(g_engine);
            requestNativeRedraw(2);
        }
        return utf8ToJString(env, "");
    }

    switch (id) {
    case CommandId::JoinLines:
    case CommandId::TrimWhitespace:
        stopAsyncParsing(g_engine);
        g_engine->isRectSelecting = false;
        g_engine->activeEmmetSession.clear();
        if (g_engine->lineStarts.empty()) rebuildLineStarts(g_engine);
        markUndoBranchIfNeeded();
        if (MiuCore::applyPaletteLineTransform(g_engine->pt, g_engine->cursors, g_engine->undo, g_engine->lineStarts, id == CommandId::JoinLines)) {
            finishBufferEdit();
        }
        break;

    case CommandId::DeleteLine:
        deleteLineCommand(g_engine);
        requestNativeRedraw(2);
        break;
    case CommandId::DuplicateLineUp:
        duplicateLinesCommand(g_engine, true);
        requestNativeRedraw(2);
        break;
    case CommandId::DuplicateLineDown:
        duplicateLinesCommand(g_engine, false);
        requestNativeRedraw(2);
        break;
    case CommandId::MoveLineUp:
        moveLinesCommand(g_engine, true);
        requestNativeRedraw(2);
        break;
    case CommandId::MoveLineDown:
        moveLinesCommand(g_engine, false);
        requestNativeRedraw(2);
        break;
    case CommandId::IndentLine:
    case CommandId::OutdentLine: {
        stopAsyncParsing(g_engine);
        g_engine->isRectSelecting = false;
        g_engine->activeEmmetSession.clear();
        if (g_engine->lineStarts.empty()) rebuildLineStarts(g_engine);
        std::vector<int> lines = getUniqueLineIndices(g_engine);
        if (!lines.empty()) {
            EditBatch batch;
            batch.beforeCursors = g_engine->cursors;
            std::sort(lines.rbegin(), lines.rend());
            const bool unindent = (id == CommandId::OutdentLine);
            for (int lineIdx : lines) {
                size_t pos = g_engine->lineStarts[lineIdx];
                if (unindent) {
                    if (pos >= g_engine->pt.length()) continue;
                    char ch = g_engine->pt.charAt(pos);
                    size_t eraseLen = 0;
                    if (ch == '\t') eraseLen = 1;
                    else if (ch == ' ') {
                        while (eraseLen < 4 && (pos + eraseLen) < g_engine->pt.length() && g_engine->pt.charAt(pos + eraseLen) == ' ') ++eraseLen;
                    }
                    if (eraseLen > 0) {
                        std::string deleted = g_engine->pt.getRange(pos, eraseLen);
                        g_engine->pt.erase(pos, eraseLen);
                        batch.ops.push_back({EditOp::Erase, pos, deleted});
                        for (auto& cur : g_engine->cursors) {
                            if (cur.head > pos) cur.head -= std::min(cur.head - pos, eraseLen);
                            if (cur.anchor > pos) cur.anchor -= std::min(cur.anchor - pos, eraseLen);
                        }
                    }
                } else {
                    g_engine->pt.insert(pos, "\t");
                    batch.ops.push_back({EditOp::Insert, pos, "\t"});
                    for (auto& cur : g_engine->cursors) {
                        if (cur.head >= pos) cur.head += 1;
                        if (cur.anchor >= pos) cur.anchor += 1;
                    }
                }
            }
            if (!batch.ops.empty()) {
                batch.afterCursors = g_engine->cursors;
                pushUndoBatch(g_engine, batch);
                finishBufferEdit();
            }
        }
        break;
    }
    case CommandId::EmmetExpand:
        if (!tryExpandEmmet(g_engine)) {
            response = ja ? "TOAST:展開できる Emmet 記法がありません" : "TOAST:No Emmet abbreviation";
        } else {
            requestNativeRedraw(2);
        }
        break;
    case CommandId::SelectNextOccurrence: {
        if (!g_engine->cursors.empty()) {
            g_engine->isRectSelecting = false;
            Cursor c = g_engine->cursors.back();
            if (!c.hasSelection()) {
                size_t targetPos = c.head;
                if (targetPos > 0) {
                    char currChar = targetPos < g_engine->pt.length() ? g_engine->pt.charAt(targetPos) : '\0';
                    char prevChar = g_engine->pt.charAt(targetPos - 1);
                    if (!isWordChar(currChar) && isWordChar(prevChar)) --targetPos;
                }
                size_t s = 0, e = 0;
                getWordBoundaries(g_engine, targetPos, s, e);
                if (s != e) g_engine->cursors.assign(1, Cursor{e, s, getXFromPos(g_engine, e)});
            } else {
                std::string query = g_engine->pt.getRange(c.start(), c.end() - c.start());
                size_t matchLen = 0;
                size_t nextPos = findText(g_engine, c.end(), query, true, true, false, false, &matchLen);
                if (nextPos == std::string::npos) nextPos = findText(g_engine, 0, query, true, true, false, false, &matchLen);
                if (nextPos != std::string::npos) {
                    bool exists = false;
                    for (const auto& cur : g_engine->cursors) if (cur.start() == nextPos) { exists = true; break; }
                    if (!exists) g_engine->cursors.push_back({nextPos + matchLen, nextPos, getXFromPos(g_engine, nextPos + matchLen)});
                }
            }
            ensureCaretVisible(g_engine);
            requestNativeRedraw(2);
        }
        break;
    }
    case CommandId::AddCursorAbove:
        addCursorCommand(g_engine, true);
        requestNativeRedraw(2);
        break;
    case CommandId::AddCursorBelow:
        addCursorCommand(g_engine, false);
        requestNativeRedraw(2);
        break;
    case CommandId::SelectLine: {
        if (!g_engine->cursors.empty()) {
            if (g_engine->lineStarts.empty()) rebuildLineStarts(g_engine);
            int li = getLineIdx(g_engine, g_engine->cursors.back().head);
            size_t s = g_engine->lineStarts[li];
            size_t e = (li + 1 < static_cast<int>(g_engine->lineStarts.size())) ? g_engine->lineStarts[li + 1] : g_engine->pt.length();
            g_engine->cursors.assign(1, Cursor{e, s, getXFromPos(g_engine, e)});
            ensureCaretVisible(g_engine);
            requestNativeRedraw(2);
        }
        break;
    }
    case CommandId::SelectWord: {
        if (!g_engine->cursors.empty()) {
            size_t pos = g_engine->cursors.back().head;
            if (pos > 0) {
                char currC = pos < g_engine->pt.length() ? g_engine->pt.charAt(pos) : '\0';
                char prevC = g_engine->pt.charAt(pos - 1);
                if (!isWordChar(currC) && isWordChar(prevC)) --pos;
            }
            size_t s = 0, e = 0;
            getWordBoundaries(g_engine, pos, s, e);
            if (e > s) g_engine->cursors.assign(1, Cursor{e, s, getXFromPos(g_engine, e)});
            ensureCaretVisible(g_engine);
            requestNativeRedraw(2);
        }
        break;
    }
    case CommandId::SingleCursor: {
        g_engine->isRectSelecting = false;
        g_engine->activeEmmetSession.clear();
        if (!g_engine->cursors.empty()) {
            Cursor last = g_engine->cursors.back();
            last.anchor = last.head;
            last.desiredX = getXFromPos(g_engine, last.head);
            g_engine->cursors.assign(1, last);
            ensureCaretVisible(g_engine);
            requestNativeRedraw(2);
        }
        break;
    }
    case CommandId::GoToBracket:
        jumpToMatchingBracketCommand(g_engine, false);
        requestNativeRedraw(2);
        break;
    case CommandId::GoToTop:
        g_engine->isRectSelecting = false;
        g_engine->cursors.assign(1, Cursor{0, 0, getXFromPos(g_engine, 0)});
        g_engine->scrollX = 0.0f; g_engine->scrollY = 0.0f;
        ensureCaretVisible(g_engine);
        requestNativeRedraw(2);
        break;
    case CommandId::GoToBottom: {
        size_t len = g_engine->pt.length();
        g_engine->isRectSelecting = false;
        g_engine->cursors.assign(1, Cursor{len, len, getXFromPos(g_engine, len)});
        ensureCaretVisible(g_engine);
        requestNativeRedraw(2);
        break;
    }
    case CommandId::FindNext:
    case CommandId::FindPrevious:
        if (g_engine->searchQuery.empty() && !g_engine->cursors.empty() && g_engine->cursors.back().hasSelection()) {
            const auto& c = g_engine->cursors.back();
            g_engine->searchQuery = g_engine->pt.getRange(c.start(), c.end() - c.start());
        }
        if (g_engine->searchQuery.empty()) return nullptr; // Let Java open search UI
        findNextCommand(g_engine, id == CommandId::FindNext);
        requestNativeRedraw(2);
        break;
    case CommandId::ToggleOverwriteMode:
        g_engine->isOverwriteMode = !g_engine->isOverwriteMode;
        response = g_engine->isOverwriteMode ? (ja ? "TOAST:上書きモード" : "TOAST:Mode: Overwrite")
                                             : (ja ? "TOAST:挿入モード" : "TOAST:Mode: Insert");
        break;

    // Line sorting, deduplication & organization (49..56)
    case CommandId::SortLinesAsc: response = applyLineBlock(PaletteLineOp::SortAsc); break;
    case CommandId::SortLinesDesc: response = applyLineBlock(PaletteLineOp::SortDesc); break;
    case CommandId::SortLinesNatural: response = applyLineBlock(PaletteLineOp::SortNatural); break;
    case CommandId::UniqueLines: response = applyLineBlock(PaletteLineOp::Unique); break;
    case CommandId::DeleteEmptyLines: response = applyLineBlock(PaletteLineOp::DeleteEmpty); break;
    case CommandId::CollapseBlankLines: response = applyLineBlock(PaletteLineOp::CollapseBlank); break;
    case CommandId::ReverseLines: response = applyLineBlock(PaletteLineOp::Reverse); break;
    case CommandId::InsertLineNumbers: response = applyLineBlock(PaletteLineOp::InsertLineNumbers); break;

    // Case, width, indentation & Markdown blocks (57..66)
    case CommandId::TitleCase: response = applyTextOp(PaletteTextOp::TitleCase, false); break;
    case CommandId::SnakeCase: response = applyTextOp(PaletteTextOp::SnakeCase, false); break;
    case CommandId::CamelCase: response = applyTextOp(PaletteTextOp::CamelCase, false); break;
    case CommandId::KebabCase: response = applyTextOp(PaletteTextOp::KebabCase, false); break;
    case CommandId::FullwidthToHalfwidth: response = applyTextOp(PaletteTextOp::FullwidthToHalfwidth, true); break;
    case CommandId::HalfwidthToFullwidth: response = applyTextOp(PaletteTextOp::HalfwidthToFullwidth, true); break;
    case CommandId::TabsToSpaces: response = applyLineBlock(PaletteLineOp::TabsToSpaces); break;
    case CommandId::SpacesToTabs: response = applyLineBlock(PaletteLineOp::SpacesToTabs); break;
    case CommandId::QuoteLines: response = applyLineBlock(PaletteLineOp::QuoteToggle); break;
    case CommandId::WrapCodeFence: response = applyLineBlock(PaletteLineOp::WrapCodeFence); break;

    case CommandId::ChangeLanguageMode: {
        if (auxArg > 0 && static_cast<size_t>(auxArg - 1) < MiuCore::languageCount) {
            const auto& lg = MiuCore::languageCatalog[static_cast<size_t>(auxArg - 1)];
            g_engine->currentFileExt = lg.ext;
            g_engine->manualLanguageOverride = true;
            loadSyntaxDefForExtension(g_engine->currentFileExt, g_engine->isDarkMode, g_engine->currentSyntax);
            g_engine->commentStateCache.clear();
            g_engine->syntaxEpoch++;
            notifyPreviewUpdateIfNeeded(g_engine);
            requestNativeRedraw(3);
            response = std::string("TOAST:Language: ") + (ja ? lg.japanese : lg.name);
        }
        break;
    }

    // Line endings & encodings (69..78)
    case CommandId::LineEndingLF:
    case CommandId::LineEndingCRLF:
    case CommandId::LineEndingCR: {
        const char* targetEol = (id == CommandId::LineEndingCRLF) ? "\r\n"
                              : (id == CommandId::LineEndingCR)   ? "\r" : "\n";
        const char* eolLabel = (id == CommandId::LineEndingCRLF) ? "TOAST:EOL: CRLF"
                             : (id == CommandId::LineEndingCR)   ? "TOAST:EOL: CR" : "TOAST:EOL: LF";
        stopAsyncParsing(g_engine);
        g_engine->isRectSelecting = false;
        g_engine->activeEmmetSession.clear();
        markUndoBranchIfNeeded();
        if (MiuCore::applyPaletteLineEnding(g_engine->pt, g_engine->cursors, g_engine->undo, g_engine->newlineStr, targetEol)) {
            finishBufferEdit();
        }
        updateTitleBarIfNeeded(g_engine);
        response = eolLabel;
        break;
    }
    case CommandId::EncodingUtf8:
        g_engine->currentEncoding = ENC_UTF8_NOBOM; g_engine->currentCharset = "UTF-8";
        g_engine->savedUndoUnreachable = true; updateDirtyFlag(g_engine); updateTitleBarIfNeeded(g_engine);
        response = "TOAST:Encoding: UTF-8";
        break;
    case CommandId::EncodingUtf8Bom:
        g_engine->currentEncoding = ENC_UTF8_BOM; g_engine->currentCharset = "UTF-8";
        g_engine->savedUndoUnreachable = true; updateDirtyFlag(g_engine); updateTitleBarIfNeeded(g_engine);
        response = "TOAST:Encoding: UTF-8 BOM";
        break;
    case CommandId::EncodingUtf16LE:
        g_engine->currentEncoding = ENC_UTF16LE; g_engine->currentCharset = "UTF-16LE";
        g_engine->savedUndoUnreachable = true; updateDirtyFlag(g_engine); updateTitleBarIfNeeded(g_engine);
        response = "TOAST:Encoding: UTF-16 LE";
        break;
    case CommandId::EncodingUtf16BE:
        g_engine->currentEncoding = ENC_UTF16BE; g_engine->currentCharset = "UTF-16BE";
        g_engine->savedUndoUnreachable = true; updateDirtyFlag(g_engine); updateTitleBarIfNeeded(g_engine);
        response = "TOAST:Encoding: UTF-16 BE";
        break;
    case CommandId::EncodingShiftJis:
        g_engine->currentEncoding = ENC_LOCAL; g_engine->currentCharset = "Shift_JIS";
        g_engine->savedUndoUnreachable = true; updateDirtyFlag(g_engine); updateTitleBarIfNeeded(g_engine);
        response = "TOAST:Encoding: Shift_JIS";
        break;
    case CommandId::ReopenWithUtf8:
    case CommandId::ReopenWithShiftJis: {
        if (g_engine->currentFilePath.empty()) return nullptr;
        MappedFile mf;
        if (!mf.open(g_engine->currentFilePath.c_str())) {
            response = ja ? "TOAST:再読み込みに失敗しました" : "TOAST:Failed to reopen file";
            break;
        }
        const bool sjis = (id == CommandId::ReopenWithShiftJis);
        std::string contentUtf8;
        MiuEncoding newEnc = sjis ? ENC_LOCAL : ENC_UTF8_NOBOM;
        std::string newCs = sjis ? "Shift_JIS" : "UTF-8";
        if (mf.size > 0) {
            if (sjis) {
                bool ok = true;
                contentUtf8 = ConvertToUtf8(env, mf.ptr, mf.size, "Shift_JIS", &ok);
                if (!ok) contentUtf8 = SanitizeUtf8(std::string(mf.ptr, mf.size));
            } else {
                const char* p = mf.ptr;
                size_t sz = mf.size;
                if (sz >= 3 && (unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB && (unsigned char)p[2] == 0xBF) {
                    newEnc = ENC_UTF8_BOM;
                    p += 3; sz -= 3;
                }
                contentUtf8 = SanitizeUtf8(std::string(p, sz));
            }
        }
        mf.close();
        stopAsyncParsing(g_engine);
        g_engine->fileMap.close();
        g_engine->convertedFileBuffer = std::move(contentUtf8);
        g_engine->pt.initFromFile(g_engine->convertedFileBuffer.data(), g_engine->convertedFileBuffer.size());
        g_engine->newlineStr = MiuCore::DetectLineEnding(g_engine->pt.origPtr, g_engine->pt.origSize, "\n");
        g_engine->currentEncoding = newEnc;
        g_engine->currentCharset = std::move(newCs);
        g_engine->undo.undoStack.clear();
        g_engine->undo.redoStack.clear();
        g_engine->savedUndoIndex = 0;
        g_engine->savedUndoUnreachable = false;
        g_engine->isDirty = false;
        g_engine->activeEmmetSession.clear();
        g_engine->isRectSelecting = false;
        g_engine->lineCaches.clear();
        g_engine->commentStateCache.clear();
        g_engine->editEpoch++;
        rebuildLineStarts(g_engine);
        size_t head = g_engine->cursors.empty() ? 0 : std::min(g_engine->cursors.back().head, g_engine->pt.length());
        while (head > 0 && head < g_engine->pt.length() && ((unsigned char)g_engine->pt.charAt(head) & 0xC0) == 0x80) --head;
        g_engine->cursors.assign(1, Cursor{head, head, getXFromPos(g_engine, head)});
        ensureCaretVisible(g_engine);
        updateTitleBarIfNeeded(g_engine);
        notifyPreviewUpdateIfNeeded(g_engine);
        requestNativeRedraw(3);
        response = sjis ? (ja ? "TOAST:Shift_JIS で再読み込みしました" : "TOAST:Reopened: Shift_JIS")
                        : (ja ? "TOAST:UTF-8 で再読み込みしました" : "TOAST:Reopened: UTF-8");
        break;
    }

    // JSON, Base64, URL, HTML, Timestamps, UUID, Stats, Theme & Preview SVG (79..96)
    case CommandId::JsonFormat: response = applyTextOp(PaletteTextOp::JsonFormat, true); break;
    case CommandId::JsonMinify: response = applyTextOp(PaletteTextOp::JsonMinify, true); break;
    case CommandId::Base64Encode: response = applyTextOp(PaletteTextOp::Base64Encode, false); break;
    case CommandId::Base64Decode: response = applyTextOp(PaletteTextOp::Base64Decode, false); break;
    case CommandId::UrlEncode: response = applyTextOp(PaletteTextOp::UrlEncode, false); break;
    case CommandId::UrlDecode: response = applyTextOp(PaletteTextOp::UrlDecode, false); break;
    case CommandId::HtmlEscape: response = applyTextOp(PaletteTextOp::HtmlEscape, false); break;
    case CommandId::HtmlUnescape: response = applyTextOp(PaletteTextOp::HtmlUnescape, false); break;
    case CommandId::InsertTimestamp:
        stopAsyncParsing(g_engine); g_engine->isRectSelecting = false; g_engine->activeEmmetSession.clear();
        markUndoBranchIfNeeded();
        if (MiuCore::applyPaletteGeneratedInsert(g_engine->pt, g_engine->cursors, g_engine->undo, []() { return MiuCore::formatLocalTimestamp(false); })) {
            finishBufferEdit();
        }
        break;
    case CommandId::InsertIsoTimestamp:
        stopAsyncParsing(g_engine); g_engine->isRectSelecting = false; g_engine->activeEmmetSession.clear();
        markUndoBranchIfNeeded();
        if (MiuCore::applyPaletteGeneratedInsert(g_engine->pt, g_engine->cursors, g_engine->undo, []() { return MiuCore::formatLocalTimestamp(true); })) {
            finishBufferEdit();
        }
        break;
    case CommandId::InsertUuid:
        stopAsyncParsing(g_engine); g_engine->isRectSelecting = false; g_engine->activeEmmetSession.clear();
        markUndoBranchIfNeeded();
        if (MiuCore::applyPaletteGeneratedInsert(g_engine->pt, g_engine->cursors, g_engine->undo, []() { return MiuCore::generateUuidV4(); })) {
            finishBufferEdit();
        }
        break;
    case CommandId::DocumentStats: {
        if (g_engine->lineStarts.empty()) rebuildLineStarts(g_engine);
        auto stats = MiuCore::computeDocumentStats(g_engine->pt, g_engine->cursors, g_engine->lineStarts.size());
        response = "TOAST:" + stats.format(ja);
        break;
    }
    case CommandId::ToggleTheme:
        g_engine->forceTheme = g_engine->isDarkMode ? 1 : 2;
        updateThemeColors(g_engine);
        requestNativeRedraw(3);
        response = g_engine->isDarkMode
            ? (ja ? "THEME:2:テーマ: ダーク" : "THEME:2:Theme: Dark")
            : (ja ? "THEME:1:テーマ: ライト" : "THEME:1:Theme: Light");
        break;
    case CommandId::ThemeSystem:
        g_engine->forceTheme = 0;
        updateThemeColors(g_engine);
        requestNativeRedraw(3);
        response = ja ? "THEME:0:テーマ: OS連動" : "THEME:0:Theme: System";
        break;
    case CommandId::CopyPreviewSvg: {
        static constexpr size_t PREVIEW_MAX_BYTES = 524288;
        std::string raw = g_engine->pt.getRange(0, std::min(g_engine->pt.length(), PREVIEW_MAX_BYTES + 1));
        auto pr = MiuPreview::renderPreview(raw, g_engine->currentFileExt, g_engine->isDarkMode, g_engine->previewNonce, g_engine->currentFilePath.empty());
        std::string svg = MiuCore::extractPreviewSvg(pr.fullHtml, raw);
        if (!svg.empty()) {
            response = std::string("CLIP:") + (ja ? "SVGをコピーしました\n" : "Copied SVG\n") + svg;
        } else {
            response = ja ? "TOAST:プレビューにSVGがありません" : "TOAST:No SVG in preview";
        }
        break;
    }
    default:
        return nullptr; // Delegate to Java MainActivity
    }

    return utf8ToJString(env, response);
}

JNIEXPORT jboolean JNICALL Java_jp_hack_miu_MainActivity_cmdExecuteCommandById(JNIEnv* env, jobject thiz, jint command) {
    jstring res = Java_jp_hack_miu_MainActivity_cmdExecutePaletteNative(env, thiz, command, 0, JNI_FALSE);
    if (!res) return JNI_FALSE;
    env->DeleteLocalRef(res);
    return JNI_TRUE;
}
