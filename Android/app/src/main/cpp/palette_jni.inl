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
JNIEXPORT jint JNICALL Java_jp_hack_miu_MainActivity_cmdPaletteAvailability(JNIEnv*, jobject) {
    std::lock_guard<std::mutex> lock(g_engineMutex);
    if (!g_engine) return 0;
    drainImeQueueLocked(g_engine);
    unsigned flags=0;
    if(!g_engine->undo.undoStack.empty()) flags |= MiuCore::NeedsUndo;
    if(!g_engine->undo.redoStack.empty()) flags |= MiuCore::NeedsRedo;
    for(const auto& c:g_engine->cursors) if(c.hasSelection()) { flags |= MiuCore::NeedsSelection; break; }
    return static_cast<jint>(flags);
}
JNIEXPORT jobjectArray JNICALL Java_jp_hack_miu_MainActivity_cmdPaletteSearch(JNIEnv* env, jobject, jstring query, jobjectArray labels, jintArray recent, jint available) {
    // Deliberately independent of g_engineMutex and the document/render thread.
    MiuCore::CommandPalette p;
    p.available = static_cast<unsigned>(available);
    if (labels) for(jsize i=0;i<env->GetArrayLength(labels) && i<static_cast<jsize>(MiuCore::commandCount);++i) {
        jstring s=static_cast<jstring>(env->GetObjectArrayElement(labels,i));
        p.labels[i]=jstringToUtf8(env,s); env->DeleteLocalRef(s);
    }
    jint ids[10]{};
    jsize size=recent ? std::min<jsize>(10,env->GetArrayLength(recent)) : 0;
    if(size) env->GetIntArrayRegion(recent,0,size,ids);
    for(jsize i=size;i>0;--i) p.remember(static_cast<MiuCore::CommandId>(ids[i-1]));
    p.search(jstringToUtf8(env,query));
    jclass strings=env->FindClass("java/lang/String");
    auto out=env->NewObjectArray(static_cast<jsize>(p.count*5),strings,nullptr); env->DeleteLocalRef(strings);
    if(!out) return nullptr;
    for(size_t i=0;i<p.count;++i) {
        auto r=p.results[i]; const auto* c=MiuCore::commandDescriptor(r.id);
        std::string label=p.label(r.id);
        if(p.mode==MiuCore::PaletteMode::Line) label+=" "+std::to_string(p.line);
        std::string values[]={std::to_string(static_cast<int>(r.id)),label,c->windowsShortcut,std::to_string(r.matchMask),std::to_string(p.mode==MiuCore::PaletteMode::Line?p.line:0)};
        for(int j=0;j<5;++j) {
            jstring value=utf8ToJString(env,values[j]);
            env->SetObjectArrayElement(out,static_cast<jsize>(i*5+j),value); env->DeleteLocalRef(value);
        }
    }
    return out;
}
JNIEXPORT jboolean JNICALL Java_jp_hack_miu_MainActivity_cmdExecuteCommandById(JNIEnv*, jobject, jint command) {
    std::lock_guard<std::mutex> lock(g_engineMutex);
    if(!g_engine) return JNI_FALSE;
    drainImeQueueLocked(g_engine);
    using MiuCore::CommandId;
    auto id=static_cast<CommandId>(command);
    if(id!=CommandId::JoinLines && id!=CommandId::TrimWhitespace) return JNI_FALSE;
    g_engine->isRectSelecting=false;
    g_engine->activeEmmetSession.active=false;
    if(MiuCore::applyPaletteLineTransform(g_engine->pt,g_engine->cursors,g_engine->undo,g_engine->lineStarts,id==CommandId::JoinLines)) {
        rebuildLineStarts(g_engine);
        for(auto& c:g_engine->cursors) c.desiredX=getXFromPos(g_engine,c.head);
        updateDirtyFlag(g_engine); ensureCaretVisible(g_engine);
    }
    return JNI_TRUE;
}
