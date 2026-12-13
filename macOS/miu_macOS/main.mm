#import <Cocoa/Cocoa.h>
#import <WebKit/WebKit.h>
#import "EditorCore.h"
#import "CommandPaletteViews.h"

static NSString *const kMiuRectangularSelectionType = @"jp.hack.miu.rectangular";
static NSString *const kMiuLineSelectionType = @"jp.hack.miu.lineselection";
static NSString *const kMiuMacRecentBookmarksKey = @"MiuMacRecentBookmarks";
static NSString *const kMiuOfflineContentRulesJson = @"[{\"trigger\":{\"url-filter\":\"^(https?|wss?):.*\"},\"action\":{\"type\":\"block\"}}]";

static inline std::string MiuStdStringFromNSString(NSString *s) {
    if (!s) return "";
    const char *u = [s UTF8String];
    return u ? std::string(u) : "";
}

static inline NSString *MiuNSStringFromStdString(const std::string &s) {
    if (s.empty()) return @"";
    NSString *ns = [[NSString alloc] initWithBytes:s.data() length:s.size() encoding:NSUTF8StringEncoding];
    if (ns) return ns;
    std::string clean = MiuCore::SanitizeUtf8(s.data(), s.size());
    ns = [[NSString alloc] initWithBytes:clean.data() length:clean.size() encoding:NSUTF8StringEncoding];
    return ns ?: @"";
}

static inline void MiuShowSaveErrorAlert(void) {
    NSAlert *errAlert = [[NSAlert alloc] init];
    [errAlert setAlertStyle:NSAlertStyleWarning];
    [errAlert setMessageText:NSLocalizedString(@"Failed to save file.", @"保存失敗")];
    [errAlert addButtonWithTitle:@"OK"];
    [errAlert runModal];
}

static inline NSURL *MiuPreviewBaseURL(void) {
    return [NSURL URLWithString:@"about:blank"];
}

static inline BOOL MiuShouldAllowPreviewNavigation(NSURL * _Nullable url, BOOL isMainFrame, WKNavigationType navType) {
    if (!isMainFrame || navType != WKNavigationTypeOther) {
        return NO;
    }
    NSString *scheme = url.scheme ? [url.scheme lowercaseString] : @"";
    NSString *absStr = url ? [[url absoluteString] lowercaseString] : @"";
    return ([absStr isEqualToString:@"about:blank"] ||
            [absStr hasPrefix:@"about:blank#"] ||
            // Newer NSURL parsers encode the fragment delimiter of opaque about: URLs.
            [absStr hasPrefix:@"about:blank%23"] ||
            [scheme isEqualToString:@"applewebdata"]);
}

static void MiuLoadOfflineContentRuleList(void (^completion)(WKContentRuleList * _Nullable ruleList)) {
    static WKContentRuleList *s_cachedRuleList = nil;
    static NSMutableArray<void (^)(WKContentRuleList *)> *s_pendingCallbacks = nil;
    static BOOL s_isCompiling = NO;

    if (s_cachedRuleList) {
        if (completion) completion(s_cachedRuleList);
        return;
    }
    if (!s_pendingCallbacks) {
        s_pendingCallbacks = [NSMutableArray array];
    }
    if (completion) {
        [s_pendingCallbacks addObject:[completion copy]];
    }
    if (s_isCompiling) {
        return;
    }
    s_isCompiling = YES;

    __block BOOL didFinishAttempt = NO;
    __block void (^finishWithRuleList)(WKContentRuleList * _Nullable) = nil;
    finishWithRuleList = ^(WKContentRuleList * _Nullable compiled) {
        if (![NSThread isMainThread]) {
            dispatch_async(dispatch_get_main_queue(), ^{
                finishWithRuleList(compiled);
            });
            return;
        }
        if (compiled) {
            s_cachedRuleList = compiled;
        }
        if (didFinishAttempt) {
            return;
        }
        didFinishAttempt = YES;
        s_isCompiling = NO;
        NSArray<void (^)(WKContentRuleList *)> *callbacks = [s_pendingCallbacks copy];
        [s_pendingCallbacks removeAllObjects];
        for (void (^cb)(WKContentRuleList *) in callbacks) {
            cb(compiled);
        }
    };

    // Guard against XPC stalls in WKContentRuleListStore so Live Preview never hangs indefinitely.
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(300 * NSEC_PER_MSEC)), dispatch_get_main_queue(), ^{
        if (!didFinishAttempt) {
            finishWithRuleList(s_cachedRuleList);
        }
    });

    WKContentRuleListStore *store = [WKContentRuleListStore defaultStore];
    if (!store) {
        finishWithRuleList(nil);
        return;
    }
    [store lookUpContentRuleListForIdentifier:@"MiuOfflineRuleList"
                            completionHandler:^(WKContentRuleList *lookedUp, NSError *lookUpErr) {
        if (lookedUp && lookUpErr == nil) {
            finishWithRuleList(lookedUp);
            return;
        }
        [store compileContentRuleListForIdentifier:@"MiuOfflineRuleList"
                            encodedContentRuleList:kMiuOfflineContentRulesJson
                                 completionHandler:^(WKContentRuleList *compiled, NSError *compileErr) {
            if (compiled && compileErr == nil) {
                finishWithRuleList(compiled);
                return;
            }
            NSString *retryId = [NSString stringWithFormat:@"MiuOfflineRuleList_%@", [[NSUUID UUID] UUIDString]];
            [store compileContentRuleListForIdentifier:retryId
                                encodedContentRuleList:kMiuOfflineContentRulesJson
                                     completionHandler:^(WKContentRuleList *retryCompiled, NSError *retryErr) {
                finishWithRuleList((retryCompiled && retryErr == nil) ? retryCompiled : nil);
            }];
        }];
    }];
}

@class EditorView;

@interface MiuPreviewMessageHandler : NSObject <WKScriptMessageHandler, WKNavigationDelegate>
@property (weak) EditorView *editorView;
@property (nonatomic, assign) BOOL previewPageLoaded;
@property (nonatomic, copy) NSString *pendingHtml;
@end

@interface MiuSplitterView : NSView
@property (weak) EditorView *editorView;
@property (nonatomic, assign) BOOL isHovered;
@property (nonatomic, assign) BOOL isDragging;
@end

@interface MiuMacWorkspaceView : NSVisualEffectView
@property (weak) EditorView *editorView;
@end

@interface MiuScroller : NSView
@property (weak) EditorView *editorView;
@property (weak) id target;
@property (nonatomic, assign) SEL action;
@property (nonatomic, assign) BOOL isVertical;
@property (nonatomic, assign) BOOL enabled;
@property (nonatomic, assign) double doubleValue;
@property (nonatomic, assign) double knobProportion;
@property (nonatomic, assign) BOOL isHovered;
@property (nonatomic, assign) BOOL isDraggingKnob;
- (NSRect)knobRect;
@end

@interface EditorView : NSView <NSTextInputClient, NSTextFieldDelegate>
{
@public
    std::shared_ptr<Editor> editor;
    MiuScroller *vScroller;
    MiuScroller *hScroller;
    NSPanel *findPanel;
    NSTextField *findLabel;
    NSTextField *findTextField;
    NSTextField *replaceTextField;
    NSTextField *replaceLabel;
    NSButton *findBtn;
    NSButton *replaceBtn;
    NSButton *replaceAllBtn;
    NSButton *matchCaseBtn;
    NSButton *wholeWordBtn;
    NSButton *regexBtn;
    WKWebView *previewWebView;
    MiuSplitterView *splitterView;
    MiuPreviewMessageHandler *previewMsgHandler;
    BOOL previewRuleListReady;
    BOOL pendingPreviewUpdate;
    NSURL *currentSecurityScopedURL;
}
- (void)saveSecurityScopedBookmarkForURL:(NSURL *)url;
- (BOOL)openURLWithSecurityScope:(NSURL *)url;
- (BOOL)openRecentPathWithBookmark:(NSString *)nsPath;
- (void)layoutSplitViews;
- (void)updatePreviewPane;
- (void)updatePreviewBackground;
- (void)updateScrollers;
- (void)applyZoom:(float)val relative:(bool)rel;
- (void)showFindPanel:(BOOL)replaceMode;
- (void)updateFindQueries;
- (void)findNextWithDirection:(BOOL)forward;
- (BOOL)isReplaceMode;
- (void)findNextAction:(id)sender;
- (void)replaceAction:(id)sender;
- (void)replaceAllAction:(id)sender;
- (void)showGoToLinePanel;
- (void)jumpToLine:(NSInteger)line;
- (void)saveDocument:(id)sender;
- (void)saveDocumentAs:(id)sender;
- (void)showFindAction:(id)sender;
- (void)showReplaceAction:(id)sender;
- (void)showGoToLineAction:(id)sender;
- (void)closeAuxiliaryPanelsAndReleaseResources;
- (void)cut:(id)sender;
- (void)copy:(id)sender;
- (void)paste:(id)sender;
- (void)selectAll:(id)sender;
- (void)undo:(id)sender;
- (void)redo:(id)sender;
- (void)toggleCommentAction:(id)sender;
- (void)toggleWordWrapAction:(id)sender;
- (void)togglePreviewAction:(id)sender;
- (void)toggleAlwaysOnTopAction:(id)sender;
- (void)showHelpAction:(id)sender;
- (void)showCommandPaletteAction:(id)sender;
@end

@implementation MiuPreviewMessageHandler
- (void)userContentController:(WKUserContentController *)userContentController didReceiveScriptMessage:(WKScriptMessage *)message {
    EditorView *ev = self.editorView;
    if (!ev || !ev->editor) return;
    if ([message.name isEqualToString:@"miuPreview"] && [message.body isKindOfClass:[NSString class]]) {
        NSString *body = (NSString *)message.body;
        ev->editor->handlePreviewMessage(MiuStdStringFromNSString(body));
    }
}
- (void)webView:(WKWebView *)webView decidePolicyForNavigationAction:(WKNavigationAction *)navigationAction decisionHandler:(void (^)(WKNavigationActionPolicy))decisionHandler {
    BOOL isMainFrame = (navigationAction.targetFrame != nil && navigationAction.targetFrame.isMainFrame);
    if (MiuShouldAllowPreviewNavigation(navigationAction.request.URL, isMainFrame, navigationAction.navigationType)) {
        decisionHandler(WKNavigationActionPolicyAllow);
    } else {
        decisionHandler(WKNavigationActionPolicyCancel);
    }
}
- (void)webView:(WKWebView *)webView didFinishNavigation:(WKNavigation *)navigation {
    self.previewPageLoaded = YES;
    EditorView *ev = self.editorView;
    if (ev) {
        [ev updatePreviewBackground];
    }
    if (ev && ev->editor && ev->editor->showPreview && ev->editor->previewInitialLoaded) {
        MiuPreview::PreviewRenderResult res = ev->editor->getPreviewRenderResult();
        if (res.isMdOrMermaidShell) {
            std::string js = MiuPreview::buildDomUpdateJs(res.bodyContent, ev->editor->isDarkMode);
            NSString *jsNS = MiuNSStringFromStdString(js);
            if (jsNS.length > 0) {
                [webView evaluateJavaScript:jsNS completionHandler:nil];
            }
        }
    }
}
- (void)webView:(WKWebView *)webView didFailProvisionalNavigation:(WKNavigation *)navigation withError:(NSError *)error {
    self.previewPageLoaded = NO;
    if (error.code == NSURLErrorCancelled) return;
    EditorView *ev = self.editorView;
    if (!ev || !ev->previewRuleListReady) return;
    NSString *html = self.pendingHtml;
    if (html) {
        self.pendingHtml = nil;
        [webView loadHTMLString:html baseURL:MiuPreviewBaseURL()];
    }
}
- (void)webView:(WKWebView *)webView didFailNavigation:(WKNavigation *)navigation withError:(NSError *)error {
    self.previewPageLoaded = NO;
    if (error.code == NSURLErrorCancelled) return;
    EditorView *ev = self.editorView;
    if (!ev || !ev->previewRuleListReady) return;
    NSString *html = self.pendingHtml;
    if (html) {
        self.pendingHtml = nil;
        [webView loadHTMLString:html baseURL:MiuPreviewBaseURL()];
    }
}
- (void)webViewWebContentProcessDidTerminate:(WKWebView *)webView {
    self.previewPageLoaded = NO;
    EditorView *ev = self.editorView;
    if (ev && ev->editor && ev->editor->showPreview) {
        ev->editor->previewInitialLoaded = false;
        [ev updatePreviewPane];
    }
}
@end

@implementation MiuSplitterView {
    NSTrackingArea *trackingArea;
}
- (instancetype)initWithFrame:(NSRect)frameRect {
    if (self = [super initWithFrame:frameRect]) {
        _isHovered = NO;
        _isDragging = NO;
        if (@available(macOS 14.0, *)) self.clipsToBounds = YES;
        [self setWantsLayer:YES];
        if (self.layer) {
            self.layer.masksToBounds = YES;
            self.layer.opaque = NO;
            self.layer.backgroundColor = [NSColor clearColor].CGColor;
        }
    }
    return self;
}
- (BOOL)isOpaque {
    return NO;
}
- (void)resetCursorRects {
    [super resetCursorRects];
    [self addCursorRect:[self bounds] cursor:[NSCursor resizeLeftRightCursor]];
}
- (void)updateTrackingAreas {
    [super updateTrackingAreas];
    if (trackingArea) {
        [self removeTrackingArea:trackingArea];
    }
    trackingArea = [[NSTrackingArea alloc] initWithRect:[self bounds]
                                                options:NSTrackingMouseEnteredAndExited | NSTrackingActiveAlways | NSTrackingInVisibleRect
                                                  owner:self
                                               userInfo:nil];
    [self addTrackingArea:trackingArea];
}
- (void)mouseEntered:(NSEvent *)event {
    self.isHovered = YES;
    [self setNeedsDisplay:YES];
}
- (void)mouseExited:(NSEvent *)event {
    self.isHovered = NO;
    [self setNeedsDisplay:YES];
}
- (void)mouseDown:(NSEvent *)event {
    self.isDragging = YES;
    [self setNeedsDisplay:YES];
}
- (void)mouseUp:(NSEvent *)event {
    self.isDragging = NO;
    [self setNeedsDisplay:YES];
}
- (void)drawRect:(NSRect)dirtyRect {
    NSRect b = [self bounds];
    NSRectClip(b);
    EditorView *ev = self.editorView;
    BOOL dark = (ev && ev->editor) ? ev->editor->isDarkMode : NO;
    if (self.isHovered || self.isDragging) {
        NSColor *sashCol = dark
            ? [NSColor colorWithSRGBRed:1.0 green:1.0 blue:1.0 alpha:0.025]
            : [NSColor colorWithSRGBRed:0.0 green:0.0 blue:0.0 alpha:0.03];
        [sashCol setFill];
        NSRectFillUsingOperation(b, NSCompositingOperationSourceOver);
    }
    NSColor *lineCol = dark
        ? [NSColor colorWithSRGBRed:1.0 green:1.0 blue:1.0 alpha:0.05]
        : [NSColor colorWithSRGBRed:0.0 green:0.0 blue:0.0 alpha:0.06];
    [lineCol setFill];
    NSRect lineRect = NSMakeRect(std::max((CGFloat)0.0, b.size.width - 1.0), 0.0, 1.0, b.size.height);
    NSRectFillUsingOperation(lineRect, NSCompositingOperationSourceOver);
}
- (void)mouseDragged:(NSEvent *)event {
    EditorView *ev = self.editorView;
    if (!ev || !ev->editor || ![self superview]) return;
    NSView *container = [self superview];
    NSPoint pt = [container convertPoint:[event locationInWindow] fromView:nil];
    CGFloat totalW = container.bounds.size.width;
    if (totalW > 100.0) {
        float ratio = std::clamp((float)(pt.x / totalW), 0.15f, 0.85f);
        ev->editor->previewSplitRatio = ratio;
        [ev layoutSplitViews];
        [ev updateScrollers];
        [ev setNeedsDisplay:YES];
    }
}
@end

@implementation MiuMacWorkspaceView
- (void)layout {
    [super layout];
    if (self.editorView) {
        [self.editorView layoutSplitViews];
    }
}
- (void)resizeSubviewsWithOldSize:(NSSize)oldSize {
    [super resizeSubviewsWithOldSize:oldSize];
    if (self.editorView) {
        [self.editorView layoutSplitViews];
    }
}
@end

@implementation MiuScroller {
    NSTrackingArea *trackingArea;
    CGFloat dragStartCoord;
    double dragStartVal;
}
- (instancetype)initWithFrame:(NSRect)frameRect {
    if (self = [super initWithFrame:frameRect]) {
        _enabled = YES;
        _doubleValue = 0.0;
        _knobProportion = 1.0;
        _isHovered = NO;
        _isDraggingKnob = NO;
        if (@available(macOS 14.0, *)) self.clipsToBounds = YES;
        [self setWantsLayer:YES];
        if (self.layer) {
            self.layer.masksToBounds = YES;
            self.layer.opaque = NO;
            self.layer.backgroundColor = [NSColor clearColor].CGColor;
        }
    }
    return self;
}
- (BOOL)isFlipped { return YES; }
- (BOOL)isOpaque { return NO; }
- (void)setDoubleValue:(double)doubleValue {
    double clamped = std::clamp(doubleValue, 0.0, 1.0);
    if (std::abs(_doubleValue - clamped) > 1e-6) {
        _doubleValue = clamped;
        [self setNeedsDisplay:YES];
    }
}
- (void)setKnobProportion:(double)knobProportion {
    double clamped = std::clamp(knobProportion, 0.0, 1.0);
    if (std::abs(_knobProportion - clamped) > 1e-6) {
        _knobProportion = clamped;
        [self setNeedsDisplay:YES];
    }
}
- (void)setEnabled:(BOOL)enabled {
    if (_enabled != enabled) {
        _enabled = enabled;
        [self setNeedsDisplay:YES];
    }
}
- (void)resetCursorRects {
    [super resetCursorRects];
    [self addCursorRect:[self bounds] cursor:[NSCursor arrowCursor]];
}
- (void)updateTrackingAreas {
    [super updateTrackingAreas];
    if (trackingArea) {
        [self removeTrackingArea:trackingArea];
    }
    trackingArea = [[NSTrackingArea alloc] initWithRect:[self bounds]
                                                options:NSTrackingMouseEnteredAndExited | NSTrackingActiveAlways | NSTrackingInVisibleRect
                                                  owner:self
                                               userInfo:nil];
    [self addTrackingArea:trackingArea];
}
- (void)mouseEntered:(NSEvent *)event {
    self.isHovered = YES;
    [self setNeedsDisplay:YES];
}
- (void)mouseExited:(NSEvent *)event {
    self.isHovered = NO;
    [self setNeedsDisplay:YES];
}
- (NSRect)knobRect {
    NSRect b = [self bounds];
    CGFloat padEnd = 2.0;
    BOOL active = self.isHovered || self.isDraggingKnob;
    CGFloat thickness = active ? 8.0 : 6.0;
    if (self.isVertical) {
        CGFloat crossInset = std::max(0.0, (b.size.width - thickness) * 0.5);
        CGFloat trackLen = std::max(0.0, b.size.height - padEnd * 2.0);
        CGFloat prop = std::clamp(self.knobProportion, 0.0, 1.0);
        CGFloat knobLen = std::min(trackLen, std::max(28.0, std::round(trackLen * prop)));
        CGFloat maxOffset = std::max(0.0, trackLen - knobLen);
        CGFloat offset = std::round(std::clamp(self.doubleValue, 0.0, 1.0) * maxOffset);
        return NSMakeRect(b.origin.x + crossInset, b.origin.y + padEnd + offset, thickness, knobLen);
    } else {
        CGFloat crossInset = std::max(0.0, (b.size.height - thickness) * 0.5);
        CGFloat trackLen = std::max(0.0, b.size.width - padEnd * 2.0);
        CGFloat prop = std::clamp(self.knobProportion, 0.0, 1.0);
        CGFloat knobLen = std::min(trackLen, std::max(28.0, std::round(trackLen * prop)));
        CGFloat maxOffset = std::max(0.0, trackLen - knobLen);
        CGFloat offset = std::round(std::clamp(self.doubleValue, 0.0, 1.0) * maxOffset);
        return NSMakeRect(b.origin.x + padEnd + offset, b.origin.y + crossInset, knobLen, thickness);
    }
}
- (void)sendActionToTarget {
    if (self.target && self.action) {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Warc-performSelector-leaks"
        [self.target performSelector:self.action withObject:self];
#pragma clang diagnostic pop
    }
}
- (void)drawRect:(NSRect)dirtyRect {
    NSRect b = [self bounds];
    NSRectClip(b);
    if (!self.enabled || self.knobProportion >= 1.0) return;
    EditorView *ev = self.editorView;
    BOOL dark = (ev && ev->editor) ? ev->editor->isDarkMode : NO;
    BOOL active = self.isHovered || self.isDraggingKnob;
    NSColor *knobColor = dark
        ? [NSColor colorWithSRGBRed:1.0 green:1.0 blue:1.0 alpha:(active ? 0.65 : 0.42)]
        : [NSColor colorWithSRGBRed:0.0 green:0.0 blue:0.0 alpha:(active ? 0.60 : 0.38)];
    NSRect kr = [self knobRect];
    if (kr.size.width > 0.0 && kr.size.height > 0.0) {
        CGFloat radius = (self.isVertical ? kr.size.width : kr.size.height) * 0.5;
        NSBezierPath *path = [NSBezierPath bezierPathWithRoundedRect:kr xRadius:radius yRadius:radius];
        [knobColor setFill];
        [path fill];
    }
}
- (void)mouseDown:(NSEvent *)event {
    if (!self.enabled) return;
    NSPoint pt = [self convertPoint:[event locationInWindow] fromView:nil];
    NSRect kr = [self knobRect];
    CGFloat padEnd = 2.0;
    CGFloat trackLen = self.isVertical
        ? std::max(0.0, self.bounds.size.height - padEnd * 2.0)
        : std::max(0.0, self.bounds.size.width - padEnd * 2.0);
    CGFloat knobLen = self.isVertical ? kr.size.height : kr.size.width;
    CGFloat maxOffset = std::max(0.0, trackLen - knobLen);
    CGFloat clickCoord = self.isVertical ? pt.y : pt.x;
    if (!NSPointInRect(pt, kr) && maxOffset > 0.0) {
        CGFloat targetOffset = std::clamp(clickCoord - padEnd - knobLen * 0.5, 0.0, maxOffset);
        _doubleValue = targetOffset / maxOffset;
        [self sendActionToTarget];
    }
    self.isDraggingKnob = YES;
    dragStartCoord = clickCoord;
    dragStartVal = _doubleValue;
    [self setNeedsDisplay:YES];
}
- (void)mouseDragged:(NSEvent *)event {
    if (!self.isDraggingKnob || !self.enabled) return;
    NSPoint pt = [self convertPoint:[event locationInWindow] fromView:nil];
    NSRect kr = [self knobRect];
    CGFloat padEnd = 2.0;
    CGFloat trackLen = self.isVertical
        ? std::max(0.0, self.bounds.size.height - padEnd * 2.0)
        : std::max(0.0, self.bounds.size.width - padEnd * 2.0);
    CGFloat knobLen = self.isVertical ? kr.size.height : kr.size.width;
    CGFloat maxOffset = std::max(0.0, trackLen - knobLen);
    if (maxOffset > 0.0) {
        CGFloat curCoord = self.isVertical ? pt.y : pt.x;
        double delta = (curCoord - dragStartCoord) / maxOffset;
        _doubleValue = std::clamp(dragStartVal + delta, 0.0, 1.0);
        [self sendActionToTarget];
        [self setNeedsDisplay:YES];
    }
}
- (void)mouseUp:(NSEvent *)event {
    self.isDraggingKnob = NO;
    [self setNeedsDisplay:YES];
}
@end

@interface FindPanel : NSPanel
@property (weak) EditorView *editorView;
@end

@implementation FindPanel
- (BOOL)performKeyEquivalent:(NSEvent *)event {
    if ([event keyCode] == 99) {
        BOOL shift = ([event modifierFlags] & NSEventModifierFlagShift) != 0;
        [self.editorView updateFindQueries];
        [self.editorView findNextWithDirection:!shift];
        return YES;
    }
    if (([event modifierFlags] & NSEventModifierFlagCommand)) {
        NSString *ch = [[event charactersIgnoringModifiers] lowercaseString];
        if ([ch isEqualToString:@"f"]) {
            BOOL replaceMode = ([event modifierFlags] & NSEventModifierFlagOption) != 0;
            [self.editorView showFindPanel:replaceMode];
            return YES;
        }
        if ([ch isEqualToString:@"h"] || [ch isEqualToString:@"r"]) {
            if ([event modifierFlags] & NSEventModifierFlagOption) {
                [self.editorView replaceAllAction:nil];
            } else {
                if ([self.editorView isReplaceMode]) {
                    [self.editorView replaceAction:nil];
                } else {
                    [self.editorView showFindPanel:YES];
                }
            }
            return YES;
        }
        if ([ch isEqualToString:@"x"]) { return [NSApp sendAction:@selector(cut:) to:nil from:self]; }
        if ([ch isEqualToString:@"c"]) { return [NSApp sendAction:@selector(copy:) to:nil from:self]; }
        if ([ch isEqualToString:@"v"]) { return [NSApp sendAction:@selector(paste:) to:nil from:self]; }
        if ([ch isEqualToString:@"a"]) { return [NSApp sendAction:@selector(selectAll:) to:nil from:self]; }
        if ([ch isEqualToString:@"z"]) {
            if ([event modifierFlags] & NSEventModifierFlagShift) {
                return [NSApp sendAction:NSSelectorFromString(@"redo:") to:nil from:self];
            } else {
                return [NSApp sendAction:NSSelectorFromString(@"undo:") to:nil from:self];
            }
        }
    }
    return [super performKeyEquivalent:event];
}
@end

@implementation EditorView {
    MiuCommandPaletteView* commandPaletteView;
    NSPoint boxSelectStartPoint;
    NSPoint dragStartPoint;
    BOOL isPotentialDragMove;
    size_t cursorsSnapshotCount;
    NSWindow *goToLineWindow;
    NSTextField *goToLineTextField;
}

- (instancetype)initWithFrame:(NSRect)fr {
    if (self = [super initWithFrame:fr]) {
        editor = std::make_shared<Editor>();
        __weak EditorView* weakSelf = self;
        editor->cbNeedsDisplay = [weakSelf]() {
            __strong EditorView *strongSelf = weakSelf;
            if (strongSelf) [strongSelf setNeedsDisplay:YES];
        };
        editor->cbUpdateScrollers = [weakSelf]() {
            __strong EditorView *strongSelf = weakSelf;
            if (strongSelf) [strongSelf updateScrollers];
        };
        editor->cbBeep = []() { NSBeep(); };
        editor->cbGetViewSize = [weakSelf](float& w, float& h) {
            __strong EditorView *strongSelf = weakSelf;
            if (strongSelf) {
                NSRect b = [strongSelf bounds];
                w = (float)b.size.width;
                h = (float)b.size.height;
            }
        };
        editor->cbUpdateTitleBar = [weakSelf]() {
            __strong EditorView *strongSelf = weakSelf;
            if (!strongSelf || !strongSelf->editor) return;
            NSWindow *window = [strongSelf window];
            if (!window) return;
            std::wstring currentPathW = strongSelf->editor->currentFilePath;
            std::wstring untitledStr = UTF8ToW(MiuStdStringFromNSString(NSLocalizedString(@"Untitled", @"新規ファイル名")));
            std::wstring fileName = currentPathW.empty() ? untitledStr : currentPathW.substr(currentPathW.find_last_of(L"/") + 1);
            std::wstring pinPrefix = strongSelf->editor->isAlwaysOnTop ? L"📌 " : L"";
            std::wstring titleText = pinPrefix + (strongSelf->editor->isDirty ? L"*" : L"") + fileName;
            [window setTitle:MiuNSStringFromStdString(WToUTF8(titleText))];
            [window setDocumentEdited:strongSelf->editor->isDirty];
            if (!currentPathW.empty()) {
                NSString *currentPathNS = MiuNSStringFromStdString(WToUTF8(currentPathW));
                if (currentPathNS.length > 0) {
                    [window setRepresentedURL:[NSURL fileURLWithPath:currentPathNS]];
                } else {
                    [window setRepresentedURL:nil];
                }
            } else {
                [window setRepresentedURL:nil];
            }
        };
        editor->cbCoordinateWriteFile = [weakSelf](const std::string& utf8Path, const std::string& rawBytes) -> bool {
            __strong EditorView *strongSelf = weakSelf;
            if (!strongSelf) return false;
            NSString *nsPath = MiuNSStringFromStdString(utf8Path);
            NSURL *targetURL = nil;
            if (strongSelf->currentSecurityScopedURL &&
                [strongSelf->currentSecurityScopedURL.path isEqualToString:nsPath]) {
                targetURL = strongSelf->currentSecurityScopedURL;
            } else if (nsPath.length > 0) {
                targetURL = [NSURL fileURLWithPath:nsPath];
            }
            if (!targetURL) return false;
            NSData *data = [NSData dataWithBytes:rawBytes.data() length:rawBytes.size()];
            __block BOOL writeSuccess = NO;
            NSError *coordError = nil;
            NSFileCoordinator *coordinator = [[NSFileCoordinator alloc] initWithFilePresenter:nil];
            [coordinator coordinateWritingItemAtURL:targetURL options:NSFileCoordinatorWritingForReplacing error:&coordError byAccessor:^(NSURL * _Nonnull newURL) {
                NSFileManager *fm = [NSFileManager defaultManager];
                NSURL *resolvedURL = [newURL URLByResolvingSymlinksInPath] ?: newURL;
                NSNumber *origPerms = nil;
                if (resolvedURL.path.length > 0 && [fm fileExistsAtPath:resolvedURL.path]) {
                    NSDictionary *attrs = [fm attributesOfItemAtPath:resolvedURL.path error:nil];
                    origPerms = attrs[NSFilePosixPermissions];
                }
                NSURL *repDir = [fm URLForDirectory:NSItemReplacementDirectory
                                           inDomain:NSUserDomainMask
                                  appropriateForURL:resolvedURL
                                             create:YES
                                              error:nil];
                if (repDir) {
                    NSURL *tmpURL = [repDir URLByAppendingPathComponent:@"miu_save.tmp"];
                    if ([data writeToURL:tmpURL options:0 error:nil]) {
                        if (resolvedURL.path.length > 0 && [fm fileExistsAtPath:resolvedURL.path]) {
                            writeSuccess = [fm replaceItemAtURL:resolvedURL
                                                  withItemAtURL:tmpURL
                                                 backupItemName:nil
                                                        options:0
                                               resultingItemURL:nil
                                                          error:nil];
                        } else {
                            writeSuccess = [fm moveItemAtURL:tmpURL toURL:resolvedURL error:nil];
                        }
                    }
                    [fm removeItemAtURL:repDir error:nil];
                }
                if (!writeSuccess) {
                    writeSuccess = [data writeToURL:resolvedURL options:NSDataWritingAtomic error:nil];
                }
                if (!writeSuccess) {
                    writeSuccess = [data writeToURL:resolvedURL options:0 error:nil];
                }
                if (!writeSuccess && ![resolvedURL isEqual:newURL]) {
                    writeSuccess = [data writeToURL:newURL options:0 error:nil];
                }
                if (writeSuccess && origPerms != nil && resolvedURL.path.length > 0) {
                    [fm setAttributes:@{NSFilePosixPermissions: origPerms} ofItemAtPath:resolvedURL.path error:nil];
                }
            }];
            return (coordError == nil && writeSuccess) ? true : false;
        };
        editor->cbSetAlwaysOnTop = [weakSelf](bool onTop) {
            __strong EditorView *strongSelf = weakSelf;
            if (!strongSelf || ![strongSelf window]) return;
            [[strongSelf window] setLevel:onTop ? NSFloatingWindowLevel : NSNormalWindowLevel];
        };
        editor->cbUpdatePreview = [weakSelf]() {
            __strong EditorView *strongSelf = weakSelf;
            if (strongSelf) {
                [strongSelf layoutSplitViews];
                [strongSelf updatePreviewPane];
            }
        };
        editor->cbShowExternalModifyAlert = [weakSelf]() -> bool {
            __strong EditorView *strongSelf = weakSelf;
            if (!strongSelf) return false;
            NSAlert *a = [NSAlert new];
            [a setMessageText:NSLocalizedString(@"File modified externally. Reload?", @"外部変更の確認")];
            [a addButtonWithTitle:NSLocalizedString(@"Reload", @"再読み込み")];
            [a addButtonWithTitle:NSLocalizedString(@"Cancel", @"キャンセル")];
            return ([a runModal] == NSAlertFirstButtonReturn);
        };
        editor->cbConfirmOverwriteExternalModify = [weakSelf]() -> bool {
            __strong EditorView *strongSelf = weakSelf;
            if (!strongSelf) return false;
            NSAlert *a = [NSAlert new];
            [a setAlertStyle:NSAlertStyleWarning];
            [a setMessageText:NSLocalizedString(@"The file has been modified externally on disk.", @"外部変更の上書き確認")];
            [a setInformativeText:NSLocalizedString(@"Saving now will overwrite external changes made by another application.", @"外部変更の上書き詳細")];
            [a addButtonWithTitle:NSLocalizedString(@"Overwrite", @"上書き保存")];
            [a addButtonWithTitle:NSLocalizedString(@"Cancel", @"キャンセル")];
            return ([a runModal] == NSAlertFirstButtonReturn);
        };
        editor->cbHandleLossyEncodingSave = [weakSelf]() -> int {
            __strong EditorView *strongSelf = weakSelf;
            if (!strongSelf || !strongSelf->editor) return 0;
            NSAlert *a = [NSAlert new];
            [a setAlertStyle:NSAlertStyleWarning];
            [a setMessageText:NSLocalizedString(@"Some characters cannot be represented in the current encoding.", @"文字コード変換警告")];
            [a setInformativeText:NSLocalizedString(@"Saving in the current encoding would replace unrepresentable characters with '?'. Choose Save as UTF-8 to preserve all characters losslessly.", @"文字コード変換警告詳細")];
            [a addButtonWithTitle:NSLocalizedString(@"Save as UTF-8", @"UTF-8で保存")];
            [a addButtonWithTitle:NSLocalizedString(@"Save As...", @"別名で保存...")];
            [a addButtonWithTitle:NSLocalizedString(@"Cancel", @"キャンセル")];
            NSModalResponse r = [a runModal];
            if (r == NSAlertFirstButtonReturn) {
                return 1;
            }
            if (r == NSAlertSecondButtonReturn) {
                MiuEncoding prevEnc = strongSelf->editor->currentEncoding;
                uint32_t prevCp = strongSelf->editor->currentCodePage;
                strongSelf->editor->currentEncoding = ENC_UTF8_NOBOM;
                strongSelf->editor->currentCodePage = kCFStringEncodingUTF8;
                if (strongSelf->editor->saveFileAs()) {
                    return 3;
                }
                strongSelf->editor->currentEncoding = prevEnc;
                strongSelf->editor->currentCodePage = prevCp;
                return 2;
            }
            return 0;
        };
        editor->cbSetClipboard = [weakSelf](const std::string& text, bool isRect) {
            NSPasteboard *pb = [NSPasteboard generalPasteboard];
            [pb clearContents];
            [pb setString:MiuNSStringFromStdString(text) forType:NSPasteboardTypeString];
            if (isRect) [pb setData:[NSData data] forType:kMiuRectangularSelectionType];
            __strong EditorView *strongSelf = weakSelf;
            if (strongSelf && strongSelf->editor && strongSelf->editor->lastCopyWasLine) {
                [pb setData:[NSData data] forType:kMiuLineSelectionType];
            }
        };
        editor->cbGetClipboard = [weakSelf](bool& isRect) -> std::string {
            NSPasteboard *pb = [NSPasteboard generalPasteboard];
            NSString *s = [pb stringForType:NSPasteboardTypeString];
            isRect = ([pb dataForType:kMiuRectangularSelectionType] != nil);
            __strong EditorView *strongSelf = weakSelf;
            if (strongSelf && strongSelf->editor) {
                strongSelf->editor->lastCopyWasLine = ([pb dataForType:kMiuLineSelectionType] != nil);
            }
            return MiuStdStringFromNSString(s);
        };
        editor->cbShowReplaceAlert = [](int count) {
            NSAlert *alert = [[NSAlert alloc] init];
            [alert setMessageText:NSLocalizedString(@"Replace All", @"すべて置換のアラートタイトル")];
            NSString *infoFormat = NSLocalizedString(@"%lu occurrence(s) replaced.", @"置換した件数");
            [alert setInformativeText:[NSString stringWithFormat:infoFormat, (unsigned long)count]];
            [alert runModal];
        };
        editor->cbShowUnsavedAlert = [weakSelf]() -> bool {
            __strong EditorView *strongSelf = weakSelf;
            if (!strongSelf) return true;
            NSAlert *a = [NSAlert new];
            [a setMessageText:NSLocalizedString(@"Save changes?", @"変更を保存しますか？")];
            [a addButtonWithTitle:NSLocalizedString(@"Save", @"保存")];
            [a addButtonWithTitle:NSLocalizedString(@"Cancel", @"キャンセル")];
            [a addButtonWithTitle:NSLocalizedString(@"Discard", @"破棄")];
            NSModalResponse r = [a runModal];
            if (r == NSAlertFirstButtonReturn) {
                bool ok = strongSelf->editor->currentFilePath.empty()
                    ? strongSelf->editor->saveFileAs()
                    : strongSelf->editor->saveFile(strongSelf->editor->currentFilePath);
                if (!ok && !strongSelf->editor->currentFilePath.empty() && !strongSelf->editor->lastSaveAbortedByUser) {
                    MiuShowSaveErrorAlert();
                }
                return ok;
            }
            if (r == NSAlertThirdButtonReturn) return true;
            return false;
        };
        editor->cbSaveFileAs = [weakSelf]() -> bool {
            __strong EditorView *strongSelf = weakSelf;
            if (!strongSelf) return false;
            NSSavePanel *p = [NSSavePanel savePanel];
            p.canCreateDirectories = YES;
            p.allowsOtherFileTypes = YES;
            p.extensionHidden = NO;
            if ([p runModal] == NSModalResponseOK && p.URL && p.URL.path.length > 0) {
                NSURL *pickedURL = p.URL;
                NSURL *oldScopedURL = strongSelf->currentSecurityScopedURL;
                BOOL sameURL = (oldScopedURL && [oldScopedURL isEqual:pickedURL]);
                BOOL granted = sameURL ? YES : [pickedURL startAccessingSecurityScopedResource];
                strongSelf->currentSecurityScopedURL = sameURL ? oldScopedURL : (granted ? pickedURL : nil);
                bool ok = strongSelf->editor->saveFile(UTF8ToW(MiuStdStringFromNSString(pickedURL.path)));
                if (ok) {
                    if (oldScopedURL && !sameURL) {
                        [oldScopedURL stopAccessingSecurityScopedResource];
                    }
                    [strongSelf saveSecurityScopedBookmarkForURL:pickedURL];
                } else {
                    if (!sameURL && granted) {
                        [pickedURL stopAccessingSecurityScopedResource];
                    }
                    strongSelf->currentSecurityScopedURL = oldScopedURL;
                    if (!strongSelf->editor->lastSaveAbortedByUser) {
                        MiuShowSaveErrorAlert();
                    }
                }
                return ok;
            }
            return false;
        };
        editor->cbOpenFile = [weakSelf]() -> bool {
            __strong EditorView *strongSelf = weakSelf;
            if (!strongSelf) return false;
            NSOpenPanel *p = [NSOpenPanel openPanel];
            if ([p runModal] == NSModalResponseOK && p.URLs.count > 0) {
                return [strongSelf openURLWithSecurityScope:p.URLs.firstObject] ? true : false;
            }
            return false;
        };
        editor->cbToggleFullScreen = [weakSelf]() {
            __strong EditorView *strongSelf = weakSelf;
            if (strongSelf && strongSelf.window) {
                [strongSelf.window toggleFullScreen:strongSelf];
            }
        };
        editor->cbApplyThemeOverride = [weakSelf](int mode) {
            __strong EditorView *strongSelf = weakSelf;
            if (!strongSelf || !strongSelf->editor) return;
            if (strongSelf.window) {
                if (mode == 2) {
                    strongSelf.window.appearance = [NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
                } else if (mode == 1) {
                    strongSelf.window.appearance = [NSAppearance appearanceNamed:NSAppearanceNameAqua];
                } else {
                    strongSelf.window.appearance = nil;
                }
            }
            if (mode == 0) {
                BOOL sysDark = [[strongSelf.effectiveAppearance bestMatchFromAppearancesWithNames:@[NSAppearanceNameAqua, NSAppearanceNameDarkAqua]] isEqualToString:NSAppearanceNameDarkAqua];
                strongSelf->editor->isDarkMode = (bool)sysDark;
            } else {
                strongSelf->editor->isDarkMode = (mode == 2);
            }
            [strongSelf applySystemHighlightColor];
            [strongSelf updatePreviewBackground];
            if (strongSelf->splitterView) [strongSelf->splitterView setNeedsDisplay:YES];
            if (strongSelf->editor->showPreview) {
                strongSelf->editor->previewInitialLoaded = false;
                [strongSelf updatePreviewPane];
            }
            [strongSelf setNeedsDisplay:YES];
        };
        editor->cbRevealInFolder = [](const std::string& utf8Path) -> bool {
            NSString *nsP = MiuNSStringFromStdString(utf8Path);
            if (nsP.length == 0) return false;
            NSURL *u = [NSURL fileURLWithPath:nsP];
            if (!u) return false;
            [[NSWorkspace sharedWorkspace] activateFileViewerSelectingURLs:@[u]];
            return true;
        };
        editor->cbExportPreviewHtml = [weakSelf](const std::string& htmlUtf8) -> bool {
            __strong EditorView *strongSelf = weakSelf;
            if (!strongSelf || !strongSelf->editor) return false;
            NSSavePanel *p = [NSSavePanel savePanel];
            p.canCreateDirectories = YES;
            p.allowsOtherFileTypes = YES;
            p.extensionHidden = NO;
            std::string stem = MiuBuildExportFileName(WToUTF8(strongSelf->editor->currentFilePath), "", "Preview");
            p.nameFieldStringValue = MiuNSStringFromStdString(stem + ".html");
            if ([p runModal] == NSModalResponseOK && p.URL) {
                NSData *data = [NSData dataWithBytes:htmlUtf8.data() length:htmlUtf8.size()];
                return [data writeToURL:p.URL atomically:YES] ? true : false;
            }
            return false;
        };
        CGFloat sw = 14.0;
        vScroller = [[MiuScroller alloc] initWithFrame:NSMakeRect(fr.size.width - sw, 0, sw, fr.size.height - sw)];
        vScroller.editorView = self;
        vScroller.isVertical = YES;
        [vScroller setAutoresizingMask:NSViewMinXMargin | NSViewHeightSizable];
        [vScroller setTarget:self];
        [vScroller setAction:@selector(scrollAction:)];
        [self addSubview:vScroller];
        hScroller = [[MiuScroller alloc] initWithFrame:NSMakeRect(0, fr.size.height - sw, fr.size.width - sw, sw)];
        hScroller.editorView = self;
        hScroller.isVertical = NO;
        [hScroller setAutoresizingMask:NSViewWidthSizable | NSViewMinYMargin];
        [hScroller setTarget:self];
        [hScroller setAction:@selector(scrollAction:)];
        [self addSubview:hScroller];
        [self registerForDraggedTypes:@[NSPasteboardTypeFileURL]];
        [[NSNotificationCenter defaultCenter] addObserver:self
                                                 selector:@selector(systemColorsDidChange:)
                                                     name:NSSystemColorsDidChangeNotification
                                                   object:nil];
    }
    return self;
}

- (void)updatePreviewBackground {
    BOOL dark = editor ? editor->isDarkMode : NO;
    NSColor *bgColor = dark
        ? [NSColor colorWithSRGBRed:0.0 green:0.0 blue:0.0 alpha:1.0]
        : [NSColor colorWithSRGBRed:1.0 green:1.0 blue:1.0 alpha:1.0];
    NSView *container = [self superview];
    if (container) {
        if (@available(macOS 14.0, *)) container.clipsToBounds = YES;
        [container setNeedsDisplay:YES];
    }
    if (@available(macOS 14.0, *)) self.clipsToBounds = YES;
    [self setWantsLayer:YES];
    if (self.layer) {
        self.layer.masksToBounds = YES;
        self.layer.backgroundColor = [NSColor clearColor].CGColor;
        self.layer.opaque = NO;
    }
    if (vScroller) {
        if (vScroller.layer) {
            vScroller.layer.backgroundColor = [NSColor clearColor].CGColor;
            vScroller.layer.opaque = NO;
        }
        [vScroller setNeedsDisplay:YES];
    }
    if (hScroller) {
        if (hScroller.layer) {
            hScroller.layer.backgroundColor = [NSColor clearColor].CGColor;
            hScroller.layer.opaque = NO;
        }
        [hScroller setNeedsDisplay:YES];
    }
    if (splitterView) {
        if (@available(macOS 14.0, *)) splitterView.clipsToBounds = YES;
        [splitterView setWantsLayer:YES];
        if (splitterView.layer) {
            splitterView.layer.masksToBounds = YES;
            splitterView.layer.backgroundColor = [NSColor clearColor].CGColor;
            splitterView.layer.opaque = NO;
        }
        [splitterView setNeedsDisplay:YES];
    }
    if (!previewWebView) return;
    if (@available(macOS 14.0, *)) previewWebView.clipsToBounds = YES;
    [previewWebView setWantsLayer:YES];
    if (previewWebView.layer) {
        previewWebView.layer.masksToBounds = YES;
        previewWebView.layer.backgroundColor = bgColor.CGColor;
        previewWebView.layer.opaque = YES;
    }
    if (@available(macOS 12.0, *)) {
        previewWebView.underPageBackgroundColor = bgColor;
    }
}

- (void)ensurePreviewViewsCreated {
    if (previewWebView || ![self superview]) return;
    NSView *container = [self superview];
    previewRuleListReady = NO;
    pendingPreviewUpdate = NO;
    previewMsgHandler = [[MiuPreviewMessageHandler alloc] init];
    previewMsgHandler.editorView = self;

    WKWebViewConfiguration *cfg = [[WKWebViewConfiguration alloc] init];
    cfg.websiteDataStore = [WKWebsiteDataStore nonPersistentDataStore];
    WKUserContentController *ucc = [[WKUserContentController alloc] init];
    [ucc addScriptMessageHandler:previewMsgHandler name:@"miuPreview"];
    __weak EditorView *weakRuleSelf = self;
    MiuLoadOfflineContentRuleList(^(WKContentRuleList * _Nullable ruleList) {
        __strong EditorView *strongRuleSelf = weakRuleSelf;
        if (!strongRuleSelf) return;
        if (ruleList) {
            [ucc addContentRuleList:ruleList];
        }
        strongRuleSelf->previewRuleListReady = YES;
        if (strongRuleSelf->previewWebView &&
            (strongRuleSelf->pendingPreviewUpdate ||
             (strongRuleSelf->editor && strongRuleSelf->editor->showPreview))) {
            strongRuleSelf->pendingPreviewUpdate = NO;
            [strongRuleSelf updatePreviewPane];
        }
    });
    std::string sbJsStr = std::string("(function(){") + MiuPreview::getPreviewScrollbarJs() + "})();";
    NSString *sbJsNS = MiuNSStringFromStdString(sbJsStr);
    if (sbJsNS.length > 0) {
        WKUserScript *sbUserScript = [[WKUserScript alloc] initWithSource:sbJsNS
                                                            injectionTime:WKUserScriptInjectionTimeAtDocumentEnd
                                                         forMainFrameOnly:YES];
        [ucc addUserScript:sbUserScript];
    }
    cfg.userContentController = ucc;

    NSRect cb = container.bounds;
    CGFloat initW = std::max((CGFloat)200.0, std::floor(cb.size.width * 0.5));
    CGFloat initH = std::max((CGFloat)200.0, cb.size.height - 28.0);
    previewWebView = [[WKWebView alloc] initWithFrame:NSMakeRect(initW + 1.0, 0, initW, initH) configuration:cfg];
    previewWebView.navigationDelegate = previewMsgHandler;
    if ([previewWebView respondsToSelector:@selector(setValue:forKey:)]) {
        [previewWebView setValue:@(YES) forKey:@"drawsBackground"];
    }
    [previewWebView setHidden:YES];
    [container addSubview:previewWebView];

    splitterView = [[MiuSplitterView alloc] initWithFrame:NSMakeRect(initW - 3.0, 0, 4.0, initH)];
    splitterView.editorView = self;
    [splitterView setHidden:YES];
    [container addSubview:splitterView];
    [self updatePreviewBackground];
}

- (void)layoutSplitViews {
    NSView *container = [self superview];
    if (!container || !editor) return;
    NSRect cb = container.bounds;
    CGFloat topInset = 28.0;
    if (@available(macOS 11.0, *)) {
        topInset = container.safeAreaInsets.top;
        if (topInset < 28.0) topInset = 28.0;
    }
    CGFloat availH = std::max((CGFloat)1.0, cb.size.height - topInset);
    if (!editor->showPreview) {
        [self setFrame:NSMakeRect(0, 0, cb.size.width, availH)];
        if (splitterView) [splitterView setHidden:YES];
        if (previewWebView) [previewWebView setHidden:YES];
    } else {
        [self ensurePreviewViewsCreated];
        [self updatePreviewBackground];
        CGFloat splitLineW = 1.0;
        float splitRatio = std::isfinite(editor->previewSplitRatio)
            ? std::clamp(editor->previewSplitRatio, 0.15f, 0.85f)
            : 0.5f;
        editor->previewSplitRatio = splitRatio;
        CGFloat leftW = std::floor(cb.size.width * splitRatio);
        CGFloat rightW = std::max((CGFloat)10.0, cb.size.width - leftW - splitLineW);
        [self setFrame:NSMakeRect(0, 0, leftW, availH)];
        [splitterView setFrame:NSMakeRect(leftW - 3.0, 0, 4.0, availH)];
        [previewWebView setFrame:NSMakeRect(leftW + splitLineW, 0, rightW, availH)];
        [splitterView setHidden:NO];
        [previewWebView setHidden:NO];
        [splitterView setNeedsDisplay:YES];
    }
    [self updateScrollers];
    [self setNeedsDisplay:YES];
}

- (void)updatePreviewPane {
    if (!editor || !editor->showPreview) return;
    [self ensurePreviewViewsCreated];
    if (!previewWebView) return;
    [self updatePreviewBackground];
    if (!previewRuleListReady) {
        editor->previewInitialLoaded = false;
        pendingPreviewUpdate = YES;
        return;
    }
    MiuPreview::PreviewRenderResult res = editor->getPreviewRenderResult();
    NSString *fullHtmlNS = MiuNSStringFromStdString(res.fullHtml);
    if (fullHtmlNS.length == 0) return;

    previewMsgHandler.pendingHtml = fullHtmlNS;

    if (!editor->previewInitialLoaded || !res.isMdOrMermaidShell || !previewMsgHandler.previewPageLoaded) {
        previewMsgHandler.previewPageLoaded = NO;
        editor->previewInitialLoaded = res.isMdOrMermaidShell;
        [previewWebView loadHTMLString:fullHtmlNS baseURL:MiuPreviewBaseURL()];
    } else {
        std::string js = MiuPreview::buildDomUpdateJs(res.bodyContent, editor->isDarkMode);
        NSString *jsNS = MiuNSStringFromStdString(js);
        if (jsNS.length > 0) {
            WKWebView *wv = previewWebView;
            MiuPreviewMessageHandler *mh = previewMsgHandler;
            [wv evaluateJavaScript:jsNS completionHandler:^(id result, NSError *error) {
                if (error) {
                    mh.previewPageLoaded = NO;
                    [wv loadHTMLString:fullHtmlNS baseURL:MiuPreviewBaseURL()];
                }
            }];
        }
    }
}

- (void)saveSecurityScopedBookmarkForURL:(NSURL *)url {
    if (!url || url.path.length == 0) return;
    NSData *bm = [url bookmarkDataWithOptions:NSURLBookmarkCreationWithSecurityScope
               includingResourceValuesForKeys:nil
                                relativeToURL:nil
                                        error:nil];
    if (!bm) {
        bm = [url bookmarkDataWithOptions:0
           includingResourceValuesForKeys:nil
                            relativeToURL:nil
                                    error:nil];
    }
    if (!bm) return;
    NSDictionary *existing = [[NSUserDefaults standardUserDefaults] dictionaryForKey:kMiuMacRecentBookmarksKey];
    NSMutableDictionary *dict = existing ? [existing mutableCopy] : [NSMutableDictionary dictionary];
    dict[url.path] = bm;
    [[NSUserDefaults standardUserDefaults] setObject:dict forKey:kMiuMacRecentBookmarksKey];
}

- (BOOL)openURLWithSecurityScope:(NSURL *)url {
    if (!url || !editor || url.path.length == 0) return NO;
    NSURL *oldScopedURL = currentSecurityScopedURL;
    BOOL sameURL = (oldScopedURL && [oldScopedURL isEqual:url]);
    BOOL granted = sameURL ? YES : [url startAccessingSecurityScopedResource];
    bool ok = editor->openFileFromPath(MiuStdStringFromNSString(url.path));
    if (ok) {
        editor->showHelpPopup = false;
        if (oldScopedURL && !sameURL) {
            [oldScopedURL stopAccessingSecurityScopedResource];
        }
        currentSecurityScopedURL = sameURL ? oldScopedURL : (granted ? url : nil);
        [self saveSecurityScopedBookmarkForURL:url];
        return YES;
    }
    if (!sameURL && granted) {
        [url stopAccessingSecurityScopedResource];
    }
    return NO;
}

- (BOOL)openRecentPathWithBookmark:(NSString *)nsPath {
    if (!nsPath || nsPath.length == 0 || !editor) return NO;
    NSDictionary *dict = [[NSUserDefaults standardUserDefaults] dictionaryForKey:kMiuMacRecentBookmarksKey];
    NSData *bm = dict[nsPath];
    if (bm) {
        BOOL isStale = NO;
        NSURL *resolved = [NSURL URLByResolvingBookmarkData:bm
                                                    options:NSURLBookmarkResolutionWithSecurityScope
                                              relativeToURL:nil
                                        bookmarkDataIsStale:&isStale
                                                      error:nil];
        if (!resolved) {
            resolved = [NSURL URLByResolvingBookmarkData:bm
                                                 options:0
                                           relativeToURL:nil
                                     bookmarkDataIsStale:&isStale
                                                   error:nil];
        }
        if (resolved && [self openURLWithSecurityScope:resolved]) {
            if (isStale) [self saveSecurityScopedBookmarkForURL:resolved];
            return YES;
        }
    }
    NSURL *fallbackURL = [NSURL fileURLWithPath:nsPath];
    if (fallbackURL && [self openURLWithSecurityScope:fallbackURL]) {
        return YES;
    }
    std::string rawPath = MiuStdStringFromNSString(nsPath);
    auto &rf = editor->recentFiles;
    rf.erase(std::remove(rf.begin(), rf.end(), rawPath), rf.end());
    editor->saveRecentFiles();
    if (editor->cbUpdateRecentMenu) editor->cbUpdateRecentMenu();
    return NO;
}

- (void)applySystemHighlightColor {
    if (!editor) return;
    if (@available(macOS 10.14, *)) {
        [self.effectiveAppearance performAsCurrentDrawingAppearance:^{
            NSColor *highlightColor = [NSColor selectedTextBackgroundColor];
            NSColor *safeColor = [highlightColor colorUsingColorSpace:[NSColorSpace sRGBColorSpace]];
            if (!safeColor) safeColor = highlightColor;
            if (self->editor->colSel) CGColorRelease(self->editor->colSel);
            self->editor->colSel = [safeColor CGColor];
            CGColorRetain(self->editor->colSel);
        }];
    }
}

- (void)resetCursorRects {
    [super resetCursorRects];
    [self addCursorRect:[self bounds] cursor:[NSCursor IBeamCursor]];
}

- (void)dealloc {
    [[NSNotificationCenter defaultCenter] removeObserver:self];
    if (currentSecurityScopedURL) {
        [currentSecurityScopedURL stopAccessingSecurityScopedResource];
        currentSecurityScopedURL = nil;
    }
    if (previewWebView) {
        [previewWebView.configuration.userContentController removeScriptMessageHandlerForName:@"miuPreview"];
    }
    if (findTextField) {
        [findTextField setDelegate:nil];
        [findTextField setTarget:nil];
    }
    if (replaceTextField) {
        [replaceTextField setDelegate:nil];
        [replaceTextField setTarget:nil];
    }
}

- (void)systemColorsDidChange:(NSNotification *)notification {
    [self applySystemHighlightColor];
    [self setNeedsDisplay:YES];
}

- (NSDragOperation)draggingEntered:(id<NSDraggingInfo>)sender {
    NSPasteboard *pboard = [sender draggingPasteboard];
    if ([[pboard types] containsObject:NSPasteboardTypeFileURL]) return NSDragOperationCopy;
    return NSDragOperationNone;
}

- (BOOL)performDragOperation:(id<NSDraggingInfo>)sender {
    NSPasteboard *pboard = [sender draggingPasteboard];
    if ([[pboard types] containsObject:NSPasteboardTypeFileURL]) {
        NSArray *urls = [pboard readObjectsForClasses:@[[NSURL class]] options:nil];
        if (urls.count > 0) {
            if (editor->checkUnsavedChanges()) {
                if ([self openURLWithSecurityScope:urls[0]]) {
                    [[self window] makeKeyAndOrderFront:nil];
                    return YES;
                }
            }
        }
    }
    return NO;
}

- (BOOL)acceptsFirstResponder { return YES; }
- (BOOL)becomeFirstResponder { return YES; }
- (BOOL)isFlipped { return YES; }
- (BOOL)isOpaque { return NO; }

- (void)viewDidMoveToWindow {
    if (![self window]) return;
    NSDictionary *infoDict = [[NSBundle mainBundle] infoDictionary];
    NSString *appVersion = infoDict[@"CFBundleShortVersionString"];
    if (!appVersion) appVersion = @"1.0.59";
    NSString *versionString = [NSString stringWithFormat:@"miu v%@", appVersion];
    editor->appVersionStr = UTF8ToW([versionString UTF8String]);
    NSString *localizedHelp = NSLocalizedString(@"HelpText", @"ヘルプのショートカット一覧");
    editor->helpTextStr = UTF8ToW([localizedHelp UTF8String]);
    editor->initGraphics();
    BOOL isDark = [[self.effectiveAppearance bestMatchFromAppearancesWithNames:@[NSAppearanceNameAqua, NSAppearanceNameDarkAqua]] isEqualToString:NSAppearanceNameDarkAqua];
    editor->isDarkMode = isDark;
    editor->updateThemeColors();
    [self applySystemHighlightColor];
    [self updatePreviewBackground];
    [self layoutSplitViews];
    [self updateScrollers];
    [[self window] makeFirstResponder:self];
}

- (void)viewDidChangeEffectiveAppearance {
    [super viewDidChangeEffectiveAppearance];
    if (editor) {
        BOOL sysDark = [[self.effectiveAppearance bestMatchFromAppearancesWithNames:@[NSAppearanceNameAqua, NSAppearanceNameDarkAqua]] isEqualToString:NSAppearanceNameDarkAqua];
        BOOL isDark = (editor->themeModeOverride == 2) ? YES : ((editor->themeModeOverride == 1) ? NO : sysDark);
        if (editor->isDarkMode != (bool)isDark) {
            editor->isDarkMode = isDark;
            editor->updateThemeColors();
            [self applySystemHighlightColor];
            [self updatePreviewBackground];
            if (splitterView) [splitterView setNeedsDisplay:YES];
            if (editor->showPreview) {
                editor->previewInitialLoaded = false;
                [self updatePreviewPane];
            }
            [self setNeedsDisplay:YES];
        }
    }
}

- (void)drawRect:(NSRect)r {
    NSRectClip([self bounds]);
    if (editor) {
        BOOL sysDark = [[self.effectiveAppearance bestMatchFromAppearancesWithNames:@[NSAppearanceNameAqua, NSAppearanceNameDarkAqua]] isEqualToString:NSAppearanceNameDarkAqua];
        BOOL isDark = (editor->themeModeOverride == 2) ? YES : ((editor->themeModeOverride == 1) ? NO : sysDark);
        if (editor->isDarkMode != (bool)isDark) {
            editor->isDarkMode = isDark;
            editor->updateThemeColors();
            [self applySystemHighlightColor];
            [self updatePreviewBackground];
            if (splitterView) [splitterView setNeedsDisplay:YES];
        }
        editor->render([[NSGraphicsContext currentContext] CGContext], (float)self.bounds.size.width, (float)self.bounds.size.height);
    }
}

- (NSMenu *)menuForEvent:(NSEvent *)event {
    if (editor && event) {
        NSPoint p = [self convertPoint:[event locationInWindow] fromView:nil];
        if (p.x >= editor->gutterWidth && p.x <= self.bounds.size.width - editor->visibleVScrollWidth &&
            p.y >= 0 && p.y <= self.bounds.size.height - editor->visibleHScrollHeight) {
            bool hasSel = false;
            for (const auto& c : editor->cursors) if (c.hasSelection()) { hasSel = true; break; }
            if (!hasSel && editor->cursors.size() <= 1 && !editor->isRectSelecting) {
                size_t pos = editor->getDocPosFromPoint((float)p.x, (float)p.y);
                int li = editor->getLineIdx(pos);
                float physX = editor->getXInLine(li, pos);
                editor->cursors.clear();
                editor->cursors.push_back({ pos, pos, physX, physX, false, false });
                [self setNeedsDisplay:YES];
            }
        }
    }
    NSMenu *menu = [[NSMenu alloc] initWithTitle:@"Context"];
    [menu addItemWithTitle:NSLocalizedString(@"Undo", @"元に戻す") action:@selector(undo:) keyEquivalent:@"z"];
    NSMenuItem *redoItem = [menu addItemWithTitle:NSLocalizedString(@"Redo", @"やり直し") action:@selector(redo:) keyEquivalent:@"Z"];
    [redoItem setKeyEquivalentModifierMask:NSEventModifierFlagCommand | NSEventModifierFlagShift];
    [menu addItem:[NSMenuItem separatorItem]];
    [menu addItemWithTitle:NSLocalizedString(@"Cut", @"切り取り") action:@selector(cut:) keyEquivalent:@"x"];
    [menu addItemWithTitle:NSLocalizedString(@"Copy", @"コピー") action:@selector(copy:) keyEquivalent:@"c"];
    [menu addItemWithTitle:NSLocalizedString(@"Paste", @"貼り付け") action:@selector(paste:) keyEquivalent:@"v"];
    [menu addItem:[NSMenuItem separatorItem]];
    [menu addItemWithTitle:NSLocalizedString(@"Select All", @"すべて選択") action:@selector(selectAll:) keyEquivalent:@"a"];
    return menu;
}

- (BOOL)validateMenuItem:(NSMenuItem *)menuItem {
    if (!editor) return NO;
    SEL action = [menuItem action];
    if (action == @selector(undo:)) return !editor->undo.undoStack.empty();
    if (action == @selector(redo:)) return !editor->undo.redoStack.empty();
    if (action == @selector(paste:)) {
        NSString *s = [[NSPasteboard generalPasteboard] stringForType:NSPasteboardTypeString];
        return (s != nil && [s length] > 0);
    }
    if (action == @selector(selectAll:) || action == @selector(cut:) || action == @selector(copy:)) {
        return editor->pt.length() > 0;
    }
    return YES;
}

- (void)cut:(id)sender { if (editor) { editor->cutToClipboard(); [self setNeedsDisplay:YES]; } }
- (void)copy:(id)sender { if (editor) { editor->copyToClipboard(); } }
- (void)paste:(id)sender { if (editor) { editor->pasteFromClipboard(); [self setNeedsDisplay:YES]; } }
- (void)selectAll:(id)sender { if (editor) { editor->selectAll(); [self setNeedsDisplay:YES]; } }
- (void)undo:(id)sender { if (editor) { editor->performUndo(); [self setNeedsDisplay:YES]; } }
- (void)redo:(id)sender { if (editor) { editor->performRedo(); [self setNeedsDisplay:YES]; } }
- (void)toggleCommentAction:(id)sender { if (editor) { editor->toggleComment(); [self setNeedsDisplay:YES]; } }
- (void)toggleWordWrapAction:(id)sender { if (editor) { editor->toggleWordWrap(); [self setNeedsDisplay:YES]; } }
- (void)togglePreviewAction:(id)sender {
    if (editor) {
        editor->showHelpPopup = false;
        editor->togglePreview();
        [self setNeedsDisplay:YES];
    }
}
- (void)toggleAlwaysOnTopAction:(id)sender { if (editor) { editor->toggleAlwaysOnTop(); [self setNeedsDisplay:YES]; } }
- (void)showCommandPaletteAction:(id)sender {
    if (!editor) return;
    if (commandPaletteView.superview) { [commandPaletteView close]; return; }
    if ([self hasMarkedText]) { [self unmarkText]; [[self inputContext] discardMarkedText]; }
    editor->showHelpPopup = false;
    MiuPreparePalette(editor.get());
    NSView* host = self.superview ?: self;
    commandPaletteView = [[MiuCommandPaletteView alloc] initWithFrame:host.bounds];
    commandPaletteView.editor = editor.get(); commandPaletteView.returnView = self;
    __weak EditorView* weakSelf = self;
    editor->cbPaletteAction = [weakSelf](MiuCore::CommandId id) -> bool {
        EditorView* view = weakSelf; if (!view) return false;
        using MiuCore::CommandId;
        switch(id) {
        case CommandId::NewFile: [NSApp sendAction:@selector(newDocument:) to:nil from:view]; break;
        case CommandId::Open: [NSApp sendAction:@selector(openDocument:) to:nil from:view]; break;
        case CommandId::Save: [view saveDocument:nil]; break;
        case CommandId::SaveAs: [view saveDocumentAs:nil]; break;
        case CommandId::Find: [view showFindAction:nil]; break;
        case CommandId::Replace: [view showReplaceAction:nil]; break;
        case CommandId::GoToLine: [view showGoToLineAction:nil]; break;
        case CommandId::ClearRecentFiles:
            [NSApp sendAction:@selector(clearRecentFilesAction:) to:nil from:view];
            if (view->editor) view->editor->showToastPopup("Cleared Recent Files", 1400);
            break;
        default: return false;
        }
        return true;
    };
    [host addSubview:commandPaletteView positioned:NSWindowAbove relativeTo:nil];
    [commandPaletteView setNeedsLayout:YES]; [commandPaletteView layoutSubtreeIfNeeded];
    [self.window makeFirstResponder:commandPaletteView.queryField];
    [self setNeedsDisplay:YES];
}
- (void)showHelpAction:(id)sender { if (editor) { editor->showHelpPopup = !editor->showHelpPopup; [self setNeedsDisplay:YES]; } }
- (void)saveDocument:(id)sender {
    if (!editor) return;
    if (editor->currentFilePath.empty()) {
        editor->saveFileAs();
    } else if (!editor->saveFile(editor->currentFilePath) && !editor->lastSaveAbortedByUser) {
        MiuShowSaveErrorAlert();
    }
    [self setNeedsDisplay:YES];
}
- (void)saveDocumentAs:(id)sender {
    if (!editor) return;
    editor->saveFileAs();
    [self setNeedsDisplay:YES];
}
- (void)showFindAction:(id)sender { [self showFindPanel:NO]; }
- (void)showReplaceAction:(id)sender { [self showFindPanel:YES]; }
- (void)showGoToLineAction:(id)sender { [self showGoToLinePanel]; }
- (void)closeAuxiliaryPanelsAndReleaseResources {
    if (findPanel) {
        if ([findPanel parentWindow]) {
            [[findPanel parentWindow] removeChildWindow:findPanel];
        }
        [findPanel orderOut:nil];
        [findPanel close];
        findPanel = nil;
    }
    if (goToLineWindow) {
        if (self.window && goToLineWindow.sheetParent == self.window) {
            [self.window endSheet:goToLineWindow];
        }
        [goToLineWindow orderOut:nil];
        [goToLineWindow close];
        goToLineWindow = nil;
        goToLineTextField = nil;
    }
    if (currentSecurityScopedURL) {
        [currentSecurityScopedURL stopAccessingSecurityScopedResource];
        currentSecurityScopedURL = nil;
    }
}

- (void)updateScrollers {
    if (!editor) return;
    NSRect b = [self bounds];
    CGFloat sw = 14.0;
    editor->clampScrollPositions((float)b.size.width, (float)b.size.height);
    ScrollBarLayout L = editor->getScrollBarLayout((float)b.size.width, (float)b.size.height);
    VScrollBarRange R = editor->getVerticalScrollBarRange((float)b.size.width, (float)b.size.height);
    bool needsV = L.needV;
    bool needsH = L.needH;
    float visibleWidth = L.textAreaW;
    float maxLineWidth = editor->maxLineWidth;

    if (needsV) {
        CGFloat vHeight = needsH ? b.size.height - sw : b.size.height;
        [vScroller setFrame:NSMakeRect(b.size.width - sw, 0, sw, vHeight)];
    }
    if (needsH) {
        CGFloat hWidth = needsV ? b.size.width - sw : b.size.width;
        [hScroller setFrame:NSMakeRect(0, b.size.height - sw, hWidth, sw)];
    }
    [vScroller setHidden:!needsV];
    [hScroller setHidden:!needsH];
    editor->visibleVScrollWidth = needsV ? (float)sw : 0.0f;
    editor->visibleHScrollHeight = needsH ? (float)sw : 0.0f;

    double vProp = (R.totalUnits > 0.0) ? std::clamp(R.visibleUnits / R.totalUnits, 0.0, 1.0) : 1.0;
    [vScroller setKnobProportion:vProp];
    if (needsV && R.maxUnits > 0.0) {
        [vScroller setDoubleValue:std::clamp(R.currentUnits / R.maxUnits, 0.0, 1.0)];
        [vScroller setEnabled:YES];
    } else {
        [vScroller setDoubleValue:0.0];
        [vScroller setEnabled:NO];
        if (!needsV) {
            editor->vScrollPos = 0;
            editor->vScrollSubLine = 0;
        }
    }

    if (visibleWidth < 1.0f) visibleWidth = 1.0f;
    [hScroller setKnobProportion:std::min(1.0, (double)visibleWidth / std::max(1.0f, maxLineWidth))];
    float maxH = maxLineWidth - visibleWidth;
    if (needsH && maxH > 0) {
        [hScroller setDoubleValue:std::clamp((double)editor->hScrollPos / maxH, 0.0, 1.0)];
        [hScroller setEnabled:YES];
    } else {
        [hScroller setDoubleValue:0.0];
        [hScroller setEnabled:NO];
        editor->hScrollPos = 0;
    }
    [vScroller setNeedsDisplay:YES];
    [hScroller setNeedsDisplay:YES];
    [self setNeedsDisplay:YES];
}

- (void)scrollAction:(MiuScroller*)s {
    if (!editor) return;
    NSRect b = [self bounds];
    if (s == vScroller) {
        editor->setVerticalScrollFromRatio([s doubleValue], (float)b.size.width, (float)b.size.height);
    } else {
        ScrollBarLayout L = editor->getScrollBarLayout((float)b.size.width, (float)b.size.height);
        float maxH = std::max(0.0f, editor->maxLineWidth - L.textAreaW);
        editor->hScrollPos = std::max(0, (int)std::round([s doubleValue] * maxH));
    }
    [self setNeedsDisplay:YES];
}

- (void)applyZoom:(float)val relative:(bool)rel {
    editor->updateFont(rel ? editor->currentFontSize * val : val);
    editor->zoomPopupEndTime = std::chrono::steady_clock::now() + std::chrono::milliseconds(1000);
    editor->zoomPopupText = std::to_string((int)std::round(editor->currentFontSize)) + "px";
    [self setNeedsDisplay:YES];
}

- (void)mouseDown:(NSEvent *)e {
    if (!editor) return;
    if (editor->showHelpPopup) { editor->showHelpPopup = false; [self setNeedsDisplay:YES]; }
    [[self window] makeFirstResponder:self];
    if (!editor->imeComp.empty()) {
        [self unmarkText];
        [[self inputContext] discardMarkedText];
    }
    NSPoint p = [self convertPoint:[e locationInWindow] fromView:nil];
    if (p.x > self.bounds.size.width - editor->visibleVScrollWidth || p.y > self.bounds.size.height - editor->visibleHScrollHeight) return;

    NSInteger clicks = [e clickCount];
    bool isOption = ([e modifierFlags] & NSEventModifierFlagOption) != 0;
    bool isShift = ([e modifierFlags] & NSEventModifierFlagShift) != 0;
    bool isCommand = ([e modifierFlags] & NSEventModifierFlagCommand) != 0;

    isPotentialDragMove = NO;
    editor->isDraggingSelection = false;
    editor->isGutterDragging = false;
    editor->activeEmmetSession.active = false;
    editor->rollbackPadding();
    editor->isRectSelecting = false;

    size_t pos = editor->getDocPosFromPoint((float)p.x, (float)p.y);
    int li = editor->getLineIdx(pos);

    // Gutter click -> line selection
    if (p.x < editor->gutterWidth) {
        editor->isGutterDragging = true;
        editor->gutterAnchorLine = li;
        editor->selectLinesRange(li, li, isCommand);
        return;
    }

    if (clicks == 2) {
        editor->selectWordAt(pos, isCommand);
        return;
    } else if (clicks >= 3) {
        editor->selectLineAt(pos, isCommand);
        return;
    }

    if (isShift && !isOption && !editor->cursors.empty()) {
        Cursor& c = editor->cursors.back();
        c.head = pos;
        c.desiredX = editor->getXInLine(li, pos);
        c.isVirtual = false;
        [self setNeedsDisplay:YES];
        return;
    }

    // Check if clicking inside an existing selection to initiate drag-and-drop move
    if (!isOption && !isShift && !isCommand && editor->isPointInSelection(pos)) {
        isPotentialDragMove = YES;
        dragStartPoint = p;
        [self setNeedsDisplay:YES];
        return;
    }

    if (!isOption && !isShift && !isCommand) {
        editor->cursors.clear();
    }
    boxSelectStartPoint = p;
    cursorsSnapshotCount = editor->cursors.size();
    float docX = (float)p.x - editor->gutterWidth + (float)editor->hScrollPos;
    float snappedX = docX;
    if (editor->charWidth > 0) {
        int cols = (int)std::round(docX / editor->charWidth);
        if (cols < 0) cols = 0;
        snappedX = (float)cols * editor->charWidth;
    }
    float physX = editor->getXInLine(li, pos);
    Cursor newCursor;
    newCursor.head = pos;
    newCursor.anchor = pos;
    newCursor.isVirtual = false;
    if (isOption && (snappedX > physX + (editor->charWidth * 0.5f))) {
        newCursor.desiredX = snappedX;
        newCursor.isVirtual = true;
    } else {
        newCursor.desiredX = physX;
        newCursor.isVirtual = false;
    }
    newCursor.originalAnchorX = newCursor.desiredX;
    editor->cursors.push_back(newCursor);
    if (isCommand) editor->mergeCursors();
    [self setNeedsDisplay:YES];
}

- (void)mouseDragged:(NSEvent *)e {
    NSPoint p = [self convertPoint:[e locationInWindow] fromView:nil];
    bool isOption = ([e modifierFlags] & NSEventModifierFlagOption) != 0;

    // Auto-scroll when dragging near/outside view edges
    NSRect b = [self bounds];
    if (p.y < 0) {
        editor->scrollVisualLines(-1);
    } else if (p.y > b.size.height - editor->visibleHScrollHeight) {
        editor->scrollVisualLines(1);
    }

    size_t pos = editor->getDocPosFromPoint((float)p.x, (float)p.y);

    if (editor->isGutterDragging) {
        int headLine = editor->getLineIdx(pos);
        editor->selectLinesRange(editor->gutterAnchorLine, headLine, false);
        return;
    }

    if (isPotentialDragMove) {
        double dx = p.x - dragStartPoint.x;
        double dy = p.y - dragStartPoint.y;
        if (std::hypot(dx, dy) > 3.0) {
            editor->isDraggingSelection = true;
        }
        if (editor->isDraggingSelection) {
            editor->dragDropTargetPos = pos;
            editor->ensureCaretVisible();
            [self setNeedsDisplay:YES];
        }
        return;
    }

    auto snapToGrid = [&](float rawX) -> float {
        if (editor->charWidth <= 0) return rawX;
        int cols = (int)std::round(rawX / editor->charWidth);
        if (cols < 0) cols = 0;
        return (float)cols * editor->charWidth;
    };
    if (isOption) {
        if (editor->lineStarts.empty()) editor->rebuildLineStarts();
        if (editor->lineStarts.empty()) return;
        int maxLi = std::max(0, (int)editor->lineStarts.size() - 1);
        editor->cursors.clear();
        float startY = std::min((float)boxSelectStartPoint.y, (float)p.y);
        float endY = std::max((float)boxSelectStartPoint.y, (float)p.y);
        int startLine = (int)std::floor((startY + (float)editor->vScrollPos * editor->lineHeight) / editor->lineHeight);
        int endLine = (int)std::floor((endY + (float)editor->vScrollPos * editor->lineHeight) / editor->lineHeight);
        startLine = std::clamp(startLine, 0, maxLi);
        endLine = std::clamp(endLine, 0, maxLi);
        float rawStartX = (float)boxSelectStartPoint.x - editor->gutterWidth + (float)editor->hScrollPos;
        float rawEndX = (float)p.x - editor->gutterWidth + (float)editor->hScrollPos;
        float gridStartX = snapToGrid(rawStartX), gridEndX = snapToGrid(rawEndX);
        editor->isRectSelecting = true;
        editor->rectAnchorLine = startLine;
        editor->rectHeadLine = endLine;
        editor->rectAnchorX = gridStartX;
        editor->rectHeadX = gridEndX;
        editor->updateRectSelection();
    } else {
        if (!editor->cursors.empty()) {
            Cursor& c = editor->cursors.back();
            c.head = pos;
            int li = editor->getLineIdx(pos);
            c.desiredX = editor->getXInLine(li, pos);
            c.isVirtual = false;
        }
    }
    editor->ensureCaretVisible();
    [self setNeedsDisplay:YES];
}

- (void)mouseUp:(NSEvent *)e {
    NSPoint p = [self convertPoint:[e locationInWindow] fromView:nil];
    if (editor->isDraggingSelection) {
        size_t targetPos = editor->getDocPosFromPoint((float)p.x, (float)p.y);
        editor->isDraggingSelection = false;
        isPotentialDragMove = NO;
        editor->performDragMove(targetPos);
        return;
    }
    if (isPotentialDragMove) {
        isPotentialDragMove = NO;
        size_t pos = editor->getDocPosFromPoint((float)p.x, (float)p.y);
        int li = editor->getLineIdx(pos);
        float physX = editor->getXInLine(li, pos);
        editor->cursors.clear();
        editor->cursors.push_back({ pos, pos, physX, physX, false, false });
    }
    editor->isGutterDragging = false;
    editor->mergeCursors();
    [self setNeedsDisplay:YES];
}

- (void)showFindPanel:(BOOL)replaceMode {
    editor->isReplaceMode = replaceMode;
    auto [candidate, _] = editor->getHighlightTarget();
    bool hasSelection = !editor->cursors.empty() && editor->cursors.back().hasSelection();
    if (hasSelection && !candidate.empty()) editor->searchQuery = candidate;
    else if (editor->searchQuery.empty() && !candidate.empty()) editor->searchQuery = candidate;
    if (!findPanel) {
        findPanel = [[FindPanel alloc] initWithContentRect:NSMakeRect(0, 0, 360, 185)
                                                 styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskUtilityWindow | NSWindowStyleMaskNonactivatingPanel
                                                   backing:NSBackingStoreBuffered defer:NO];
        [(FindPanel*)findPanel setEditorView:self];
        [findPanel setLevel:NSFloatingWindowLevel];
        [findPanel setHidesOnDeactivate:NO];
        [findPanel setReleasedWhenClosed:NO];
        NSRect parentFrame = [[self window] frame];
        NSRect panelFrame = [findPanel frame];
        panelFrame.origin.x = parentFrame.origin.x + (parentFrame.size.width - panelFrame.size.width) / 2.0;
        panelFrame.origin.y = parentFrame.origin.y + (parentFrame.size.height - panelFrame.size.height) / 2.0;
        [findPanel setFrame:panelFrame display:NO];
        NSView *cv = [findPanel contentView];
        findLabel = [NSTextField labelWithString:NSLocalizedString(@"Find:", @"検索ラベル")];
        [cv addSubview:findLabel];
        findTextField = [NSTextField textFieldWithString:@""];
        [findTextField setDelegate:self];
        [findTextField setTarget:self];
        [findTextField setAction:@selector(findNextAction:)];
        [cv addSubview:findTextField];
        replaceLabel = [NSTextField labelWithString:NSLocalizedString(@"Replace:", @"置換ラベル")];
        [cv addSubview:replaceLabel];
        replaceTextField = [NSTextField textFieldWithString:@""];
        [replaceTextField setDelegate:self];
        [cv addSubview:replaceTextField];
        matchCaseBtn = [NSButton checkboxWithTitle:NSLocalizedString(@"Match Case", @"大文字小文字を区別") target:self action:@selector(findOptionsChanged:)];
        [cv addSubview:matchCaseBtn];
        wholeWordBtn = [NSButton checkboxWithTitle:NSLocalizedString(@"Whole Word", @"単語単位") target:self action:@selector(findOptionsChanged:)];
        [cv addSubview:wholeWordBtn];
        regexBtn = [NSButton checkboxWithTitle:NSLocalizedString(@"Regex", @"正規表現") target:self action:@selector(findOptionsChanged:)];
        [cv addSubview:regexBtn];
        findBtn = [NSButton buttonWithTitle:NSLocalizedString(@"Find Next", @"次を検索") target:self action:@selector(findNextAction:)];
        [findBtn setKeyEquivalent:@"\r"];
        [findBtn setToolTip:NSLocalizedString(@"Find Next (F3)", @"次を検索のツールチップ")];
        [cv addSubview:findBtn];
        replaceBtn = [NSButton buttonWithTitle:NSLocalizedString(@"Replace", @"置換") target:self action:@selector(replaceAction:)];
        [replaceBtn setKeyEquivalent:@"r"];
        [replaceBtn setKeyEquivalentModifierMask:NSEventModifierFlagCommand];
        [replaceBtn setToolTip:NSLocalizedString(@"Replace (⌘R)", @"置換のツールチップ")];
        [cv addSubview:replaceBtn];
        replaceAllBtn = [NSButton buttonWithTitle:NSLocalizedString(@"Replace All", @"すべて置換") target:self action:@selector(replaceAllAction:)];
        [replaceAllBtn setKeyEquivalent:@"r"];
        [replaceAllBtn setKeyEquivalentModifierMask:NSEventModifierFlagCommand | NSEventModifierFlagOption];
        [replaceAllBtn setToolTip:NSLocalizedString(@"Replace All (⌥⌘R)", @"すべて置換のツールチップ")];
        [cv addSubview:replaceAllBtn];
        [matchCaseBtn setState:editor->searchMatchCase ? NSControlStateValueOn : NSControlStateValueOff];
        [wholeWordBtn setState:editor->searchWholeWord ? NSControlStateValueOn : NSControlStateValueOff];
        [regexBtn setState:editor->searchRegex ? NSControlStateValueOn : NSControlStateValueOff];
    }
    [findPanel setTitle:replaceMode ? NSLocalizedString(@"Replace", @"置換パネルタイトル") : NSLocalizedString(@"Find", @"検索パネルタイトル")];
    [replaceLabel setHidden:!replaceMode];
    [replaceTextField setHidden:!replaceMode];
    [replaceBtn setHidden:!replaceMode];
    [replaceAllBtn setHidden:!replaceMode];
    CGFloat panelHeight = 185;
    [findPanel setContentSize:NSMakeSize(360, panelHeight)];
    [findLabel setFrame:NSMakeRect(10, 150, 65, 20)];
    [findTextField setFrame:NSMakeRect(80, 150, 260, 22)];
    [replaceLabel setFrame:NSMakeRect(10, 120, 65, 20)];
    [replaceTextField setFrame:NSMakeRect(80, 120, 260, 22)];
    [matchCaseBtn setFrame:NSMakeRect(80, 95, 260, 20)];
    [wholeWordBtn setFrame:NSMakeRect(80, 75, 260, 20)];
    [regexBtn setFrame:NSMakeRect(80, 55, 260, 20)];
    [replaceAllBtn setFrame:NSMakeRect(70, 10, 105, 32)];
    [replaceBtn setFrame:NSMakeRect(175, 10, 85, 32)];
    [findBtn setFrame:NSMakeRect(260, 10, 90, 32)];
    if (!editor->searchQuery.empty()) [findTextField setStringValue:MiuNSStringFromStdString(editor->searchQuery)];
    if (!editor->replaceQuery.empty()) [replaceTextField setStringValue:MiuNSStringFromStdString(editor->replaceQuery)];
    [[self window] addChildWindow:findPanel ordered:NSWindowAbove];
    [findPanel makeKeyAndOrderFront:nil];
    [findPanel makeFirstResponder:findTextField];
}

- (void)updateFindQueries {
    editor->searchQuery = MiuStdStringFromNSString([findTextField stringValue]);
    editor->replaceQuery = MiuStdStringFromNSString([replaceTextField stringValue]);
}

- (void)controlTextDidChange:(NSNotification *)obj {
    if ([obj object] == findTextField || [obj object] == replaceTextField) {
        [self updateFindQueries];
        [self setNeedsDisplay:YES];
    }
}

- (BOOL)control:(NSControl *)control textView:(NSTextView *)textView doCommandBySelector:(SEL)commandSelector {
    if (commandSelector == @selector(insertNewline:)) {
        if (control == findTextField) {
            [self findNextAction:nil];
            return YES;
        } else if (control == replaceTextField) {
            [self replaceAction:nil];
            return YES;
        }
    } else if (commandSelector == @selector(cancelOperation:)) {
        [findPanel orderOut:nil];
        [[self window] makeFirstResponder:self];
        return YES;
    }
    return NO;
}

- (void)findOptionsChanged:(NSButton *)sender {
    editor->searchMatchCase = ([matchCaseBtn state] == NSControlStateValueOn);
    editor->searchWholeWord = ([wholeWordBtn state] == NSControlStateValueOn);
    editor->searchRegex = ([regexBtn state] == NSControlStateValueOn);
    [self setNeedsDisplay:YES];
}

- (void)findNextWithDirection:(BOOL)forward {
    if (editor) {
        if (editor->searchQuery.empty()) {
            [self showFindPanel:NO];
        } else {
            editor->findNext(forward);
        }
    }
}

- (BOOL)isReplaceMode {
    return editor ? editor->isReplaceMode : NO;
}

- (void)findNextAction:(id)sender { [self updateFindQueries]; editor->findNext(true); }
- (void)replaceAction:(id)sender { [self updateFindQueries]; editor->replaceNext(); }
- (void)replaceAllAction:(id)sender { [self updateFindQueries]; editor->replaceAll(); }

- (void)jumpToLine:(NSInteger)line {
    if (!editor) return;
    if (editor->lineStarts.empty()) editor->rebuildLineStarts();
    if (editor->lineStarts.empty()) return;
    if (line < 1) line = 1;
    int totalLines = (int)editor->lineStarts.size();
    if (line > totalLines) line = totalLines;
    int lineIdx = (int)line - 1;
    size_t newPos = editor->lineStarts[lineIdx];
    editor->cursors.clear();
    editor->cursors.push_back({ newPos, newPos, 0.0f, 0.0f, false, false });
    editor->ensureCaretVisible();
    [self setNeedsDisplay:YES];
}

- (void)showGoToLinePanel {
    if (goToLineWindow && [goToLineWindow isVisible]) return;
    NSRect rect = NSMakeRect(0, 0, 300, 120);
    goToLineWindow = [[NSWindow alloc] initWithContentRect:rect
                                                 styleMask:NSWindowStyleMaskTitled
                                                   backing:NSBackingStoreBuffered
                                                     defer:NO];
    [goToLineWindow setReleasedWhenClosed:NO];
    NSTextField *label = [NSTextField labelWithString:NSLocalizedString(@"Line Number:", nil)];
    [label setFrame:NSMakeRect(20, 80, 260, 20)];
    [goToLineWindow.contentView addSubview:label];
    goToLineTextField = [[NSTextField alloc] initWithFrame:NSMakeRect(20, 50, 260, 24)];
    [goToLineTextField setPlaceholderString:@"1..."];
    if (!editor->cursors.empty()) {
        int currentLine = editor->getLineIdx(editor->cursors.back().head) + 1;
        [goToLineTextField setStringValue:[NSString stringWithFormat:@"%d", currentLine]];
    }
    [goToLineWindow.contentView addSubview:goToLineTextField];
    NSButton *goBtn = [NSButton buttonWithTitle:NSLocalizedString(@"Go", nil) target:self action:@selector(performGoToLineAction:)];
    [goBtn setFrame:NSMakeRect(190, 10, 90, 30)];
    [goBtn setKeyEquivalent:@"\r"];
    [goToLineWindow.contentView addSubview:goBtn];
    NSButton *cancelBtn = [NSButton buttonWithTitle:NSLocalizedString(@"Cancel", nil) target:self action:@selector(cancelGoToLineAction:)];
    [cancelBtn setFrame:NSMakeRect(100, 10, 90, 30)];
    [cancelBtn setKeyEquivalent:@"\033"];
    [goToLineWindow.contentView addSubview:cancelBtn];
    [goToLineWindow setInitialFirstResponder:goToLineTextField];
    [self.window beginSheet:goToLineWindow completionHandler:nil];
}

- (void)performGoToLineAction:(id)sender {
    NSInteger line = [goToLineTextField integerValue];
    [self jumpToLine:line];
    [self.window endSheet:goToLineWindow];
    [goToLineWindow orderOut:nil];
    goToLineWindow = nil;
    goToLineTextField = nil;
    [self.window makeFirstResponder:self];
}

- (void)cancelGoToLineAction:(id)sender {
    [self.window endSheet:goToLineWindow];
    [goToLineWindow orderOut:nil];
    goToLineWindow = nil;
    goToLineTextField = nil;
    [self.window makeFirstResponder:self];
}

- (void)keyDown:(NSEvent *)e {
    if (!editor) return;
    if (editor->lineStarts.empty()) editor->rebuildLineStarts();
    if (editor->lineStarts.empty()) return;
    unsigned short code = [e keyCode];
    NSString *chars = [e charactersIgnoringModifiers];
    bool cmd = ([e modifierFlags] & NSEventModifierFlagCommand) != 0;
    bool shift = ([e modifierFlags] & NSEventModifierFlagShift) != 0;
    bool ctrl = ([e modifierFlags] & NSEventModifierFlagControl) != 0;
    bool opt = ([e modifierFlags] & NSEventModifierFlagOption) != 0;

    if (cmd && shift && !opt && !ctrl && code == 35) { [self showCommandPaletteAction:nil]; return; }
    if (cmd && shift && !opt && !ctrl && code == 31) {
        if (!commandPaletteView.superview) [self showCommandPaletteAction:nil];
        [commandPaletteView enterSubMode:@"@"];
        return;
    }

    if (editor->showHelpPopup) {
        editor->showHelpPopup = false;
        [self setNeedsDisplay:YES];
        if (code == 122) return;
    }
    bool isOptionToggleShortcut = (opt && !cmd && !ctrl && !shift && (code == 6 || code == 35 || code == 17));
    if ([self hasMarkedText]) {
        if (!cmd && !isOptionToggleShortcut) {
            [self.inputContext handleEvent:e];
            return;
        }
        [self unmarkText];
        [[self inputContext] discardMarkedText];
    }
    if (code == 122) { // F1
        editor->showHelpPopup = true;
        [self setNeedsDisplay:YES];
        return;
    }
    if (code == 53) { // Escape
        editor->rollbackPadding();
        editor->isRectSelecting = false;
        editor->activeEmmetSession.active = false;
        if (editor->cursors.size() > 1 || (editor->cursors.size() == 1 && editor->cursors[0].hasSelection())) {
            Cursor lastC = editor->cursors.back();
            lastC.anchor = lastC.head;
            editor->cursors.clear();
            editor->cursors.push_back(lastC);
            [self setNeedsDisplay:YES];
            return;
        }
    }

    if (code == 114 && !cmd && !ctrl && !opt && !shift) { // Insert (Overwrite Mode)
        editor->isOverwriteMode = !editor->isOverwriteMode;
        [self setNeedsDisplay:YES];
        return;
    }
    if (code == 103 && !cmd && !ctrl && !opt && !shift) { // F11 FullScreen
        [[self window] toggleFullScreen:nil];
        return;
    }

    // Option+Z (Word Wrap), Option+P (Live Preview), Option+T (Always on Top)
    if (opt && !cmd && !ctrl && !shift) {
        if (code == 6) { editor->toggleWordWrap(); [self setNeedsDisplay:YES]; return; } // Z
        if (code == 35) { editor->togglePreview(); [self setNeedsDisplay:YES]; return; } // P
        if (code == 17) { editor->toggleAlwaysOnTop(); [self setNeedsDisplay:YES]; return; } // T
    }

    // Tab / Shift+Tab (Emmet expansion & tabstops, or indent/unindent)
    if (code == 48 && !cmd && !ctrl && !opt) {
        if (!shift && editor->tryExpandEmmet()) {
            [self setNeedsDisplay:YES];
            return;
        }
        if (editor->jumpEmmetTabstop(!shift)) {
            [self setNeedsDisplay:YES];
            return;
        }
        if (shift) {
            editor->unindentLines();
        } else {
            bool isRectMode = editor->cursors.size() > 1;
            if (isRectMode) editor->insertAtCursors("\t");
            else editor->indentLines(false);
        }
        [self setNeedsDisplay:YES];
        return;
    }

    if (cmd && (code == 126 || code == 115) && !opt) {
        editor->jumpToFileEdge(true, shift);
        return;
    }
    if (cmd && (code == 125 || code == 119) && !opt) {
        editor->jumpToFileEdge(false, shift);
        return;
    }
    if (code == 115 || code == 119) { // Home / End
        if (editor->wordWrapEnabled) {
            if (code == 115) editor->moveVisualHome(shift);
            else editor->moveVisualEnd(shift);
            return;
        }
        for (auto& c : editor->cursors) {
            if (code == 115) {
                c.head = editor->lineStarts[editor->getLineIdx(c.head)];
            } else {
                int li = editor->getLineIdx(c.head);
                size_t nextLineStart = (li + 1 < (int)editor->lineStarts.size()) ? editor->lineStarts[li + 1] : editor->pt.length();
                if (nextLineStart > editor->lineStarts[li] && editor->pt.charAt(nextLineStart - 1) == '\n') nextLineStart--;
                if (nextLineStart > editor->lineStarts[li] && editor->pt.charAt(nextLineStart - 1) == '\r') nextLineStart--;
                c.head = nextLineStart;
            }
            c.desiredX = editor->getXFromPos(c.head);
            if (!shift) { c.anchor = c.head; c.originalAnchorX = c.desiredX; }
            c.isVirtual = false;
        }
        editor->ensureCaretVisible();
        [self setNeedsDisplay:YES];
        return;
    }
    if (code == 116 || code == 121) { // PageUp / PageDown
        float viewHeight = [self bounds].size.height - editor->visibleHScrollHeight;
        int pageLines = std::max(1, (int)(viewHeight / editor->lineHeight) - 1);
        if (editor->wordWrapEnabled) {
            for (int i = 0; i < pageLines; ++i) {
                editor->moveVisualUpDown(code == 116, shift);
            }
            [self setNeedsDisplay:YES];
            return;
        }
        int totalLines = (int)editor->lineStarts.size();
        int maxLineIdx = std::max(0, totalLines - 1);
        for (auto& c : editor->cursors) {
            int currentLine = editor->getLineIdx(c.head);
            int newLine = currentLine;
            if (code == 116) { newLine = std::max(0, currentLine - pageLines); }
            else { newLine = std::min(maxLineIdx, currentLine + pageLines); }
            if (code == 121 && newLine == maxLineIdx && currentLine == maxLineIdx) c.head = editor->pt.length();
            else c.head = editor->getPosFromLineAndX(newLine, c.desiredX);
            if (!shift) { c.anchor = c.head; c.originalAnchorX = c.desiredX; }
            c.isVirtual = false;
        }
        if (code == 116) editor->vScrollPos = std::max(0, editor->vScrollPos - pageLines);
        else editor->vScrollPos = std::min(maxLineIdx, editor->vScrollPos + pageLines);
        editor->ensureCaretVisible();
        [self setNeedsDisplay:YES];
        return;
    }
    if (code == 99) { // F3
        [self findNextWithDirection:!shift];
        return;
    }
    if (cmd && opt && !ctrl && !shift) {
        NSString *lowerOptChar = [chars lowercaseString];
        if ([lowerOptChar isEqualToString:@"f"]) { [self showFindPanel:YES]; return; }
    }
    if (cmd && !opt) {
        NSString *lowerChar = [chars lowercaseString];
        if (ctrl && [lowerChar isEqualToString:@"f"]) { [[self window] toggleFullScreen:nil]; return; }
        if ([lowerChar isEqualToString:@"q"]) { [NSApp terminate:nil]; return; }
        if ([lowerChar isEqualToString:@"w"]) { [[self window] performClose:nil]; return; }
        if ([lowerChar isEqualToString:@"/"] || code == 44) { editor->toggleComment(); [self setNeedsDisplay:YES]; return; }
        if ([lowerChar isEqualToString:@"b"] || code == 11) { editor->jumpToMatchingBracket(shift); [self setNeedsDisplay:YES]; return; }
        if ([lowerChar isEqualToString:@"u"]) { editor->convertSelectedText(!shift); return; }
        if (shift && ([lowerChar isEqualToString:@"k"] || [lowerChar isEqualToString:@"l"])) { editor->deleteLine(); [self setNeedsDisplay:YES]; return; }
        if ([lowerChar isEqualToString:@"d"]) { editor->selectNextOccurrence(); [self setNeedsDisplay:YES]; return; }
        if ([lowerChar isEqualToString:@"a"]) { editor->selectAll(); [self setNeedsDisplay:YES]; return; }
        if ([lowerChar isEqualToString:@"s"]) {
            if (shift || editor->currentFilePath.empty()) {
                editor->saveFileAs();
            } else {
                if (!editor->saveFile(editor->currentFilePath) && !editor->lastSaveAbortedByUser) {
                    MiuShowSaveErrorAlert();
                }
            }
            [self setNeedsDisplay:YES];
            return;
        }
        if ([lowerChar isEqualToString:@"c"]) { editor->copyToClipboard(); return; }
        if ([lowerChar isEqualToString:@"x"]) { editor->cutToClipboard(); [self setNeedsDisplay:YES]; return; }
        if ([lowerChar isEqualToString:@"v"]) { editor->pasteFromClipboard(); [self setNeedsDisplay:YES]; return; }
        if ([lowerChar isEqualToString:@"z"]) { shift ? editor->performRedo() : editor->performUndo(); [self setNeedsDisplay:YES]; return; }
        if ([lowerChar isEqualToString:@"y"]) { editor->performRedo(); [self setNeedsDisplay:YES]; return; }
        if ([lowerChar isEqualToString:@"o"]) { [NSApp sendAction:@selector(openDocument:) to:nil from:self]; return; }
        if ([lowerChar isEqualToString:@"n"]) { [NSApp sendAction:@selector(newDocument:) to:nil from:self]; return; }
        if ([lowerChar isEqualToString:@"0"]) { [self applyZoom:14.0f relative:false]; return; }
        if ([lowerChar isEqualToString:@"+"] || [lowerChar isEqualToString:@"="]) { [self applyZoom:1.1f relative:true]; return; }
        if ([lowerChar isEqualToString:@"-"]) { [self applyZoom:0.9f relative:true]; return; }
        if ([lowerChar isEqualToString:@"]"]) { editor->indentLines(true); [self setNeedsDisplay:YES]; return; }
        if ([lowerChar isEqualToString:@"["]) { editor->unindentLines(); [self setNeedsDisplay:YES]; return; }
        if ([lowerChar isEqualToString:@"f"]) { [self showFindPanel:NO]; return; }
        if ([lowerChar isEqualToString:@"h"] || [lowerChar isEqualToString:@"r"]) { [self showFindPanel:YES]; return; }
        if ([lowerChar isEqualToString:@"l"] || [lowerChar isEqualToString:@"g"]) { [self showGoToLinePanel]; return; }
    }

    // Arrow keys (123: Left, 124: Right, 125: Down, 126: Up)
    if (code >= 123 && code <= 126) {
        // Multi-cursor addition: Ctrl+Option+Up/Down or Cmd+Option+Up/Down
        if (opt && (ctrl || cmd) && !shift && (code == 126 || code == 125)) {
            editor->addCursor(code == 126);
            return;
        }
        // Keyboard rectangular selection: Option+Shift+Left/Right or Ctrl+Option+Shift+Arrows
        if (opt && shift && (code == 123 || code == 124 || ctrl)) {
            int dLine = (code == 126) ? -1 : ((code == 125) ? 1 : 0);
            int dCol = (code == 123) ? -1 : ((code == 124) ? 1 : 0);
            editor->moveRectSelection(dLine, dCol);
            return;
        }
        // Option+Up/Down: move lines; Option+Shift+Up/Down: duplicate lines
        if (code == 126 && opt && !cmd && !ctrl) {
            if (shift) editor->duplicateLines(true);
            else editor->moveLines(true);
            [self setNeedsDisplay:YES];
            return;
        }
        if (code == 125 && opt && !cmd && !ctrl) {
            if (shift) editor->duplicateLines(false);
            else editor->moveLines(false);
            [self setNeedsDisplay:YES];
            return;
        }
        // Visual Up/Down and Visual Home/End when soft wrap is active
        if ((code == 126 || code == 125) && editor->wordWrapEnabled && !opt && !cmd && !ctrl) {
            editor->moveVisualUpDown(code == 126, shift);
            return;
        }
        if ((code == 123 || code == 124) && editor->wordWrapEnabled && cmd && !opt && !ctrl) {
            if (code == 123) editor->moveVisualHome(shift);
            else editor->moveVisualEnd(shift);
            return;
        }

        editor->rollbackPadding();
        editor->isRectSelecting = false;
        float wrapW = editor->getEffectiveTextWidth((float)[self bounds].size.width);
        for (auto& c : editor->cursors) {
            if (code == 123) {
                if (c.hasSelection() && !shift && !opt && !cmd) {
                    c.head = c.start();
                    c.anchor = c.head;
                } else {
                    size_t p = c.head;
                    int li = editor->getLineIdx(p);
                    size_t lineStart = editor->lineStarts[li];
                    if (cmd) {
                        c.head = lineStart;
                    } else if (opt) {
                        if (p == lineStart && p > 0) p = editor->moveCaretVisual(p, false);
                        else {
                            while (p > lineStart && !editor->isWordChar(editor->pt.charAt(p - 1))) p--;
                            while (p > lineStart && editor->isWordChar(editor->pt.charAt(p - 1))) p--;
                        }
                        c.head = p;
                    } else {
                        c.head = editor->moveCaretVisual(c.head, false);
                    }
                }
                c.isVirtual = false;
                c.affinity = false;
            } else if (code == 124) {
                if (c.hasSelection() && !shift && !opt && !cmd) {
                    c.head = c.end();
                    c.anchor = c.head;
                    c.affinity = false;
                } else {
                    size_t p = c.head;
                    size_t len = editor->pt.length();
                    int li = editor->getLineIdx(p);
                    size_t lineStart = editor->lineStarts[li];
                    size_t lineEnd = (li + 1 < (int)editor->lineStarts.size()) ? editor->lineStarts[li + 1] : len;
                    size_t physEnd = lineEnd;
                    if (physEnd > lineStart && editor->pt.charAt(physEnd - 1) == '\n') physEnd--;
                    if (physEnd > lineStart && editor->pt.charAt(physEnd - 1) == '\r') physEnd--;
                    if (cmd) {
                        c.head = physEnd;
                        c.affinity = false;
                    } else if (opt) {
                        if (p == physEnd && p < len) p = lineEnd;
                        else {
                            while (p < physEnd && editor->isWordChar(editor->pt.charAt(p))) p++;
                            while (p < physEnd && !editor->isWordChar(editor->pt.charAt(p))) p++;
                        }
                        c.head = p;
                        c.affinity = false;
                    } else {
                        size_t nextPos = editor->moveCaretVisual(c.head, true);
                        int nextLi = editor->getLineIdx(nextPos);
                        c.affinity = (nextPos > p) && editor->isVisualLineWrapBoundary(nextLi, nextPos, wrapW);
                        c.head = nextPos;
                    }
                }
                c.isVirtual = false;
            } else if (code == 126) {
                int l = editor->getLineIdx(c.head);
                if (l > 0) {
                    size_t nextPos = editor->getPosFromLineAndX(l - 1, c.desiredX);
                    size_t prevLineStart = editor->lineStarts[l - 1];
                    size_t prevLineEnd = editor->lineStarts[l];
                    if (prevLineEnd > prevLineStart && editor->pt.charAt(prevLineEnd - 1) == '\n') prevLineEnd--;
                    if (prevLineEnd > prevLineStart && editor->pt.charAt(prevLineEnd - 1) == '\r') prevLineEnd--;
                    c.head = std::min(nextPos, prevLineEnd);
                }
                c.isVirtual = false;
            } else if (code == 125) {
                int l = editor->getLineIdx(c.head);
                if (l + 1 < (int)editor->lineStarts.size()) {
                    size_t nextPos = editor->getPosFromLineAndX(l + 1, c.desiredX);
                    size_t nextLineStart = editor->lineStarts[l + 1];
                    size_t nextLineEnd = (l + 2 < (int)editor->lineStarts.size()) ? editor->lineStarts[l + 2] : editor->pt.length();
                    if (nextLineEnd > nextLineStart && editor->pt.charAt(nextLineEnd - 1) == '\n') nextLineEnd--;
                    if (nextLineEnd > nextLineStart && editor->pt.charAt(nextLineEnd - 1) == '\r') nextLineEnd--;
                    c.head = std::min(nextPos, nextLineEnd);
                }
                c.isVirtual = false;
            }
            if (code == 123 || code == 124) c.desiredX = editor->getXFromPos(c.head);
            if (!shift) { c.anchor = c.head; c.originalAnchorX = c.desiredX; }
        }
        editor->mergeCursors();
        editor->ensureCaretVisible();
        [self setNeedsDisplay:YES];
        return;
    }
    if (![self.inputContext handleEvent:e]) [super keyDown:e];
}

- (void)scrollWheel:(NSEvent *)e {
    if ([e modifierFlags] & NSEventModifierFlagCommand) {
        float dy = [e scrollingDeltaY];
        if (dy == 0) dy = [e deltaY];
        if (dy != 0) {
            float factor = (dy > 0) ? 1.1f : 0.9f;
            editor->updateFont(editor->currentFontSize * factor);
            editor->zoomPopupText = std::to_string((int)std::round(editor->currentFontSize)) + "px";
            editor->zoomPopupEndTime = std::chrono::steady_clock::now() + std::chrono::milliseconds(1000);
            [self setNeedsDisplay:YES];
        }
        return;
    }
    int dy = (int)std::round([e deltaY]);
    if (editor->wordWrapEnabled) {
        if (dy != 0) editor->scrollVisualLines(-dy);
        return;
    }
    NSRect b = [self bounds];
    ScrollBarLayout L = editor->getScrollBarLayout((float)b.size.width, (float)b.size.height);
    int maxV = std::max(0, L.totalLines - L.visibleLines);
    editor->vScrollPos = std::clamp(editor->vScrollPos - dy, 0, maxV);
    int maxH = L.needH ? std::max(0, (int)std::ceil(editor->maxLineWidth - L.textAreaW)) : 0;
    editor->hScrollPos = std::clamp(editor->hScrollPos - (int)[e deltaX], 0, maxH);
    [self updateScrollers];
    [self setNeedsDisplay:YES];
}

- (void)insertText:(id)s replacementRange:(NSRange)r {
    NSString* t = [s isKindOfClass:[NSAttributedString class]] ? [s string] : s;
    editor->imeComp.clear();
    if ([t isEqualToString:@"\r"] || [t isEqualToString:@"\n"] || [t isEqualToString:@"\r\n"]) {
        editor->insertNewlineWithAutoIndent();
    } else {
        std::string raw = [t UTF8String] ? [t UTF8String] : "";
        std::string norm;
        norm.reserve(raw.size());
        for (size_t i = 0; i < raw.size(); ++i) {
            if (raw[i] == '\r') {
                if (i + 1 < raw.size() && raw[i + 1] == '\n') i++;
                norm += editor->newlineStr;
            } else if (raw[i] == '\n') {
                norm += editor->newlineStr;
            } else {
                norm += raw[i];
            }
        }
        bool usePadding = false;
        for (const auto& c : editor->cursors) {
            if (c.isVirtual) {
                usePadding = true;
                break;
            }
        }
        if (usePadding) {
            editor->insertAtCursorsWithPadding(norm);
        } else {
            editor->insertAtCursors(norm);
        }
    }
    [self setNeedsDisplay:YES];
}

- (void)setMarkedText:(id)s selectedRange:(NSRange)sr replacementRange:(NSRange)rr {
    NSString *str = [s isKindOfClass:[NSAttributedString class]] ? [(NSAttributedString *)s string] : (NSString *)s;
    std::string incoming = MiuStdStringFromNSString(str);
    if (editor->imeComp.empty() && !incoming.empty()) {
        bool hasSel = false;
        for (const auto& c : editor->cursors) {
            if (c.hasSelection()) {
                hasSel = true;
                break;
            }
        }
        if (hasSel) {
            editor->insertAtCursors("");
        }
    }
    editor->imeComp = std::move(incoming);
    if (!editor->imeComp.empty()) editor->ensureCaretVisible();
    [self setNeedsDisplay:YES];
}
- (void)unmarkText {
    if (editor && !editor->imeComp.empty()) {
        std::string committed = editor->imeComp;
        editor->imeComp.clear();
        bool usePadding = false;
        for (const auto& c : editor->cursors) {
            if (c.isVirtual) {
                usePadding = true;
                break;
            }
        }
        if (usePadding) {
            editor->insertAtCursorsWithPadding(committed);
        } else {
            editor->insertAtCursors(committed);
        }
    }
    [self setNeedsDisplay:YES];
}
- (BOOL)hasMarkedText { return editor && !editor->imeComp.empty(); }
- (NSRange)markedRange {
    if (![self hasMarkedText]) return NSMakeRange(NSNotFound, 0);
    NSString *compNS = MiuNSStringFromStdString(editor->imeComp);
    return NSMakeRange(0, compNS ? [compNS length] : 0);
}
- (NSRange)selectedRange { return NSMakeRange(NSNotFound, 0); }
- (void)doCommandBySelector:(SEL)s {
    if (s == @selector(deleteBackward:)) editor->backspaceAtCursors();
    else if (s == @selector(deleteForward:)) editor->deleteForwardAtCursors();
    else if (s == @selector(insertNewline:)) editor->insertNewlineWithAutoIndent();
    [self setNeedsDisplay:YES];
}
- (nullable NSAttributedString *)attributedSubstringForProposedRange:(NSRange)r actualRange:(NSRangePointer)ar { return nil; }
- (NSArray*)validAttributesForMarkedText { return @[]; }
- (NSRect)firstRectForCharacterRange:(NSRange)r actualRange:(NSRangePointer)ar {
    if (!editor || editor->cursors.empty() || ![self window]) return NSZeroRect;
    if (ar) *ar = r;
    if (editor->lineStarts.empty()) editor->rebuildLineStarts();
    if (editor->lineStarts.empty()) return NSZeroRect;
    const Cursor& c = editor->cursors.back();
    int li = editor->getLineIdx(c.head);
    float physX = editor->getXInLine(li, c.head);
    float localX = editor->gutterWidth - (float)editor->hScrollPos + physX;
    float localY = (float)(li - editor->vScrollPos) * editor->lineHeight;
    if (editor->wordWrapEnabled) {
        float vw = std::max(1.0f, (float)self.bounds.size.width - editor->gutterWidth - editor->visibleVScrollWidth);
        auto subs = editor->getVisualSubLines(li, vw);
        size_t lineStart = editor->lineStarts[li];
        size_t rel = (c.head >= lineStart) ? (c.head - lineStart) : 0;
        int subIdx = 0;
        for (int sIdx = 0; sIdx < (int)subs.size(); ++sIdx) {
            size_t se = subs[sIdx].byteStart + subs[sIdx].byteLen;
            if (rel < se || (rel == se && (c.affinity || sIdx == (int)subs.size() - 1))) {
                subIdx = sIdx;
                break;
            }
        }
        float subStartX = subs.empty() ? 0.0f : editor->getXInLine(li, lineStart + subs[subIdx].byteStart);
        localX = editor->gutterWidth + (physX - subStartX);
        int startLi = std::clamp(editor->vScrollPos, 0, std::max(0, (int)editor->lineStarts.size() - 1));
        int visDelta = 0;
        if (li >= startLi) {
            for (int k = startLi; k < li; ++k) {
                int sc = std::max(1, editor->getLineVisualCount(k, vw));
                int stSub = (k == startLi) ? std::clamp(editor->vScrollSubLine, 0, sc - 1) : 0;
                visDelta += std::max(0, sc - stSub);
            }
            int curStSub = (li == startLi) ? std::clamp(editor->vScrollSubLine, 0, std::max(0, (int)subs.size() - 1)) : 0;
            visDelta += (subIdx - curStSub);
        } else {
            for (int k = li; k < startLi; ++k) {
                int sc = std::max(1, editor->getLineVisualCount(k, vw));
                int stSub = (k == li) ? subIdx : 0;
                visDelta -= std::max(0, sc - stSub);
            }
            visDelta -= std::max(0, editor->vScrollSubLine);
        }
        localY = (float)visDelta * editor->lineHeight;
    }
    NSRect viewRect = NSMakeRect(localX, localY, 2.0, editor->lineHeight);
    return [[self window] convertRectToScreen:[self convertRect:viewRect toView:nil]];
}
- (NSUInteger)characterIndexForPoint:(NSPoint)p { return 0; }
@end

@interface CustomWindow : NSWindow @end
@implementation CustomWindow
- (BOOL)canBecomeKeyWindow { return YES; }
- (BOOL)canBecomeMainWindow { return YES; }
@end

@interface AppDelegate : NSObject <NSApplicationDelegate, NSWindowDelegate>
@property (strong) NSMutableArray<CustomWindow *> *windows;
@property (strong) NSMenu *recentFilesMenu;
- (EditorView *)activeEditorView;
- (EditorView *)findEditorViewInWindow:(NSWindow *)window;
- (void)createWindowWithURL:(NSURL *)url;
- (void)createWindowWithPath:(const char*)path;
@end

@implementation AppDelegate
- (instancetype)init {
    if (self = [super init]) {
        self.windows = [NSMutableArray array];
    }
    return self;
}

- (void)rebuildRecentFilesMenu {
    if (!self.recentFilesMenu) return;
    [self.recentFilesMenu removeAllItems];
    EditorView *v = [self findEditorViewInWindow:[NSApp keyWindow]];
    if (!v && self.windows.count > 0) v = [self findEditorViewInWindow:self.windows.firstObject];
    if (v && v->editor) {
        if (v->editor->recentFiles.empty()) v->editor->loadRecentFiles();
        for (const auto& pathStr : v->editor->recentFiles) {
            NSString *nsPath = MiuNSStringFromStdString(pathStr);
            if (nsPath.length > 0) {
                NSMenuItem *item = [[NSMenuItem alloc] initWithTitle:[nsPath lastPathComponent]
                                                              action:@selector(openRecentFileItem:)
                                                       keyEquivalent:@""];
                [item setRepresentedObject:nsPath];
                [item setToolTip:nsPath];
                [item setTarget:self];
                [self.recentFilesMenu addItem:item];
            }
        }
    }
    if (self.recentFilesMenu.numberOfItems > 0) {
        [self.recentFilesMenu addItem:[NSMenuItem separatorItem]];
    }
    NSMenuItem *clearItem = [[NSMenuItem alloc] initWithTitle:NSLocalizedString(@"Clear Menu", @"履歴を消去")
                                                       action:@selector(clearRecentFilesAction:)
                                                keyEquivalent:@""];
    [clearItem setTarget:self];
    [self.recentFilesMenu addItem:clearItem];
}

- (void)openRecentFileItem:(NSMenuItem *)sender {
    NSString *path = [sender representedObject];
    if (!path) return;
    EditorView *v = [self activeEditorView];
    if (v && v->editor) {
        if (v->editor->checkUnsavedChanges()) {
            [v openRecentPathWithBookmark:path];
        }
    } else {
        [self createWindowWithPath:nullptr];
        EditorView *newV = [self findEditorViewInWindow:self.windows.lastObject];
        if (newV) {
            [newV openRecentPathWithBookmark:path];
        }
    }
}

- (void)clearRecentFilesAction:(id)sender {
    BOOL clearedViaEditor = NO;
    for (CustomWindow *win in self.windows) {
        EditorView *ev = [self findEditorViewInWindow:win];
        if (ev && ev->editor) {
            ev->editor->clearRecentFiles();
            clearedViaEditor = YES;
        }
    }
    if (!clearedViaEditor) {
        Editor tempEditor;
        tempEditor.clearRecentFiles();
    }
    [[NSUserDefaults standardUserDefaults] removeObjectForKey:kMiuMacRecentBookmarksKey];
    [[NSDocumentController sharedDocumentController] clearRecentDocuments:nil];
    [self rebuildRecentFilesMenu];
}

- (void)createWindowWithURL:(NSURL *)url {
    NSUInteger style = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskResizable | NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskFullSizeContentView;
    CustomWindow *win = [[CustomWindow alloc] initWithContentRect:NSMakeRect(0, 0, 860, 620) styleMask:style backing:NSBackingStoreBuffered defer:NO];
    [win setReleasedWhenClosed:NO];
    [win setTitlebarAppearsTransparent:YES];
    [win setTitleVisibility:NSWindowTitleVisible];
    [win setTitlebarSeparatorStyle:NSTitlebarSeparatorStyleNone];
    MiuMacWorkspaceView *visualEffectView = [[MiuMacWorkspaceView alloc] initWithFrame:win.contentView.bounds];
    visualEffectView.material = NSVisualEffectMaterialSidebar;
    visualEffectView.blendingMode = NSVisualEffectBlendingModeBehindWindow;
    visualEffectView.state = NSVisualEffectStateFollowsWindowActiveState;
    visualEffectView.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    if (@available(macOS 14.0, *)) visualEffectView.clipsToBounds = YES;
    [win setContentView:visualEffectView];

    CGFloat titleBarHeight = 28.0;
    NSRect contentRect = visualEffectView.bounds;
    contentRect.origin.y = 0;
    contentRect.size.height -= titleBarHeight;
    EditorView *v = [[EditorView alloc] initWithFrame:contentRect];
    if (@available(macOS 14.0, *)) v.clipsToBounds = YES;
    [v setWantsLayer:YES];
    v.layer.masksToBounds = YES;
    v.layer.backgroundColor = [NSColor clearColor].CGColor;
    v.layer.opaque = NO;
    visualEffectView.editorView = v;

    __weak AppDelegate *weakDelegate = self;
    v->editor->cbUpdateRecentMenu = [weakDelegate]() {
        __strong AppDelegate *strongDelegate = weakDelegate;
        if (strongDelegate) [strongDelegate rebuildRecentFilesMenu];
    };

    if (url && url.isFileURL && url.path.length > 0) {
        if (![v openURLWithSecurityScope:url]) {
            v->editor->newFile();
        }
    } else {
        v->editor->newFile();
        v->editor->showHelpPopup = true;
    }
    [visualEffectView addSubview:v];
    [v updatePreviewBackground];
    [v layoutSplitViews];

    [win center];
    [win setDelegate:self];
    [win setBackgroundColor:[NSColor blackColor]];
    [win makeKeyAndOrderFront:nil];
    [win makeFirstResponder:v];
    [self.windows addObject:win];
    [self rebuildRecentFilesMenu];
}

- (void)createWindowWithPath:(const char*)path {
    NSURL *url = nil;
    if (path && *path) {
        NSString *nsP = MiuNSStringFromStdString(std::string(path));
        if (nsP.length > 0) {
            url = [NSURL fileURLWithPath:nsP];
        }
    }
    [self createWindowWithURL:url];
}

- (void)windowDidResize:(NSNotification *)notification {
    CustomWindow *win = (CustomWindow *)notification.object;
    EditorView *v = [self findEditorViewInWindow:win];
    if (v) {
        [v layoutSplitViews];
        [v updateScrollers];
    }
}

- (void)windowDidBecomeKey:(NSNotification *)notification {
    CustomWindow *win = (CustomWindow *)notification.object;
    EditorView *v = [self findEditorViewInWindow:win];
    if (v && v->editor) {
        v->editor->checkFileModification();
        [self rebuildRecentFilesMenu];
    }
}

- (void)setupMenuBar {
    NSString *appTitleNS = [NSString stringWithUTF8String:WToUTF8(APP_TITLE).c_str()];
    NSMenu *mainMenu = [NSMenu new];
    [NSApp setMainMenu:mainMenu];

    // App menu
    NSMenuItem *appMenuItem = [NSMenuItem new];
    [mainMenu addItem:appMenuItem];
    NSMenu *appMenu = [NSMenu new];
    [appMenuItem setSubmenu:appMenu];
    NSString *quitFmt = NSLocalizedString(@"Quit", @"終了");
    NSString *quitTitle = [quitFmt containsString:@"%@"]
        ? [NSString stringWithFormat:quitFmt, appTitleNS]
        : [NSString stringWithFormat:@"%@ %@", quitFmt, appTitleNS];
    [appMenu addItemWithTitle:quitTitle action:@selector(terminate:) keyEquivalent:@"q"];

    // File menu
    NSMenuItem *fileMenuItem = [NSMenuItem new];
    [mainMenu addItem:fileMenuItem];
    NSMenu *fileMenu = [[NSMenu alloc] initWithTitle:NSLocalizedString(@"File", @"ファイル")];
    [fileMenuItem setSubmenu:fileMenu];
    [fileMenu addItemWithTitle:NSLocalizedString(@"New", @"新規") action:@selector(newDocument:) keyEquivalent:@"n"];
    [fileMenu addItemWithTitle:NSLocalizedString(@"Open...", @"開く...") action:@selector(openDocument:) keyEquivalent:@"o"];
    NSMenuItem *recentItem = [[NSMenuItem alloc] initWithTitle:NSLocalizedString(@"Open Recent", @"最近使った項目を開く") action:nil keyEquivalent:@""];
    self.recentFilesMenu = [[NSMenu alloc] initWithTitle:NSLocalizedString(@"Open Recent", @"最近使った項目を開く")];
    [recentItem setSubmenu:self.recentFilesMenu];
    [fileMenu addItem:recentItem];
    [fileMenu addItem:[NSMenuItem separatorItem]];
    [fileMenu addItemWithTitle:NSLocalizedString(@"Save", @"保存") action:@selector(saveDocument:) keyEquivalent:@"s"];
    NSMenuItem *saveAsItem = [fileMenu addItemWithTitle:NSLocalizedString(@"Save As...", @"別名で保存...") action:@selector(saveDocumentAs:) keyEquivalent:@"S"];
    [saveAsItem setKeyEquivalentModifierMask:NSEventModifierFlagCommand | NSEventModifierFlagShift];
    [fileMenu addItem:[NSMenuItem separatorItem]];
    [fileMenu addItemWithTitle:NSLocalizedString(@"Close", @"閉じる") action:@selector(performClose:) keyEquivalent:@"w"];

    // Edit menu
    NSMenuItem *editMenuItem = [NSMenuItem new];
    [mainMenu addItem:editMenuItem];
    NSMenu *editMenu = [[NSMenu alloc] initWithTitle:NSLocalizedString(@"Edit", @"編集")];
    [editMenuItem setSubmenu:editMenu];
    [editMenu addItemWithTitle:NSLocalizedString(@"Undo", @"元に戻す") action:@selector(undo:) keyEquivalent:@"z"];
    NSMenuItem *redoMenuItem = [editMenu addItemWithTitle:NSLocalizedString(@"Redo", @"やり直し") action:@selector(redo:) keyEquivalent:@"Z"];
    [redoMenuItem setKeyEquivalentModifierMask:NSEventModifierFlagCommand | NSEventModifierFlagShift];
    [editMenu addItem:[NSMenuItem separatorItem]];
    [editMenu addItemWithTitle:NSLocalizedString(@"Cut", @"切り取り") action:@selector(cut:) keyEquivalent:@"x"];
    [editMenu addItemWithTitle:NSLocalizedString(@"Copy", @"コピー") action:@selector(copy:) keyEquivalent:@"c"];
    [editMenu addItemWithTitle:NSLocalizedString(@"Paste", @"貼り付け") action:@selector(paste:) keyEquivalent:@"v"];
    [editMenu addItemWithTitle:NSLocalizedString(@"Select All", @"すべて選択") action:@selector(selectAll:) keyEquivalent:@"a"];
    [editMenu addItem:[NSMenuItem separatorItem]];
    [editMenu addItemWithTitle:NSLocalizedString(@"Find...", @"検索...") action:@selector(showFindAction:) keyEquivalent:@"f"];
    NSMenuItem *replaceItem = [editMenu addItemWithTitle:NSLocalizedString(@"Replace...", @"置換...") action:@selector(showReplaceAction:) keyEquivalent:@"f"];
    [replaceItem setKeyEquivalentModifierMask:NSEventModifierFlagCommand | NSEventModifierFlagOption];
    [editMenu addItemWithTitle:NSLocalizedString(@"Go to Line...", @"指定行へ移動...") action:@selector(showGoToLineAction:) keyEquivalent:@"g"];
    [editMenu addItem:[NSMenuItem separatorItem]];
    [editMenu addItemWithTitle:NSLocalizedString(@"Toggle Comment", @"コメント切替") action:@selector(toggleCommentAction:) keyEquivalent:@"/"];

    // View menu
    NSMenuItem *viewMenuItem = [NSMenuItem new];
    [mainMenu addItem:viewMenuItem];
    NSMenu *viewMenu = [[NSMenu alloc] initWithTitle:NSLocalizedString(@"View", @"表示")];
    [viewMenuItem setSubmenu:viewMenu];
    NSMenuItem* paletteItem = [viewMenu addItemWithTitle:NSLocalizedString(@"Command Palette", nil) action:@selector(showCommandPaletteAction:) keyEquivalent:@"p"];
    paletteItem.keyEquivalentModifierMask = NSEventModifierFlagCommand | NSEventModifierFlagShift;
    NSMenuItem *wrapItem = [viewMenu addItemWithTitle:NSLocalizedString(@"Word Wrap", @"折り返し") action:@selector(toggleWordWrapAction:) keyEquivalent:@"z"];
    [wrapItem setKeyEquivalentModifierMask:NSEventModifierFlagOption];
    NSMenuItem *prevItem = [viewMenu addItemWithTitle:NSLocalizedString(@"Live Preview", @"プレビュー") action:@selector(togglePreviewAction:) keyEquivalent:@"p"];
    [prevItem setKeyEquivalentModifierMask:NSEventModifierFlagOption];
    NSMenuItem *topItem = [viewMenu addItemWithTitle:NSLocalizedString(@"Always on Top", @"最前面表示") action:@selector(toggleAlwaysOnTopAction:) keyEquivalent:@"t"];
    [topItem setKeyEquivalentModifierMask:NSEventModifierFlagOption];
}

- (void)applicationDidFinishLaunching:(NSNotification *)n {
    [self setupMenuBar];
    [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
    [NSApp activateIgnoringOtherApps:YES];
    NSArray *args = [[NSProcessInfo processInfo] arguments];
    if (args.count > 1 && [args[1] isKindOfClass:[NSString class]] && ![args[1] hasPrefix:@"-"]) {
        std::string argPath = MiuStdStringFromNSString(args[1]);
        [self createWindowWithPath:argPath.empty() ? nullptr : argPath.c_str()];
    } else if (self.windows.count == 0) {
        [self createWindowWithPath:nullptr];
    }
}

- (EditorView *)activeEditorView {
    EditorView *v = [self findEditorViewInWindow:[NSApp keyWindow]];
    if (!v) v = [self findEditorViewInWindow:[NSApp mainWindow]];
    if (!v && self.windows.count > 0) v = [self findEditorViewInWindow:self.windows.firstObject];
    return v;
}

- (void)application:(NSApplication *)application openURLs:(NSArray<NSURL *> *)urls {
    for (NSURL *url in urls) {
        if (!url || !url.isFileURL || url.path.length == 0) continue;
        if (self.windows.count == 1) {
            CustomWindow *onlyWin = self.windows.firstObject;
            EditorView *onlyView = [self findEditorViewInWindow:onlyWin];
            if (onlyView && onlyView->editor &&
                onlyView->editor->currentFilePath.empty() &&
                !onlyView->editor->isDirty &&
                onlyView->editor->pt.length() == 0) {
                if ([onlyView openURLWithSecurityScope:url]) {
                    [onlyWin makeKeyAndOrderFront:nil];
                    [onlyWin makeFirstResponder:onlyView];
                    [self rebuildRecentFilesMenu];
                    continue;
                }
            }
        }
        [self createWindowWithURL:url];
    }
}

- (void)application:(NSApplication *)sender openFiles:(NSArray<NSString *> *)filenames {
    NSMutableArray<NSURL *> *urls = [NSMutableArray arrayWithCapacity:filenames.count];
    for (NSString *path in filenames) {
        if (path.length > 0) {
            NSURL *u = [NSURL fileURLWithPath:path];
            if (u) [urls addObject:u];
        }
    }
    if (urls.count > 0) {
        [self application:sender openURLs:urls];
    }
    [sender replyToOpenOrPrint:NSApplicationDelegateReplySuccess];
}

- (void)newDocument:(id)sender {
    EditorView *v = [self activeEditorView];
    if (v && v->editor) {
        if (!v->editor->checkUnsavedChanges()) return;
        v->editor->isDirty = false;
        if (v->currentSecurityScopedURL) {
            [v->currentSecurityScopedURL stopAccessingSecurityScopedResource];
            v->currentSecurityScopedURL = nil;
        }
        v->editor->newFile();
    } else {
        [self createWindowWithURL:nil];
    }
}

- (void)openDocument:(id)sender {
    EditorView *v = [self activeEditorView];
    if (v && v->editor) {
        v->editor->openFile();
    } else {
        [self createWindowWithURL:nil];
        CustomWindow *newWin = self.windows.lastObject;
        EditorView *newV = [self findEditorViewInWindow:newWin];
        if (newV && newV->editor) newV->editor->openFile();
    }
}

- (void)saveDocument:(id)sender {
    EditorView *v = [self activeEditorView];
    if (v) [v saveDocument:sender];
}

- (void)saveDocumentAs:(id)sender {
    EditorView *v = [self activeEditorView];
    if (v) [v saveDocumentAs:sender];
}

- (void)showFindAction:(id)sender {
    EditorView *v = [self activeEditorView];
    if (v) [v showFindAction:sender];
}

- (void)showReplaceAction:(id)sender {
    EditorView *v = [self activeEditorView];
    if (v) [v showReplaceAction:sender];
}

- (void)showGoToLineAction:(id)sender {
    EditorView *v = [self activeEditorView];
    if (v) [v showGoToLineAction:sender];
}

- (void)toggleCommentAction:(id)sender {
    EditorView *v = [self activeEditorView];
    if (v) [v toggleCommentAction:sender];
}

- (void)toggleWordWrapAction:(id)sender {
    EditorView *v = [self activeEditorView];
    if (v) [v toggleWordWrapAction:sender];
}

- (void)togglePreviewAction:(id)sender {
    EditorView *v = [self activeEditorView];
    if (v) [v togglePreviewAction:sender];
}

- (void)toggleAlwaysOnTopAction:(id)sender {
    EditorView *v = [self activeEditorView];
    if (v) [v toggleAlwaysOnTopAction:sender];
}

- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)sender { return YES; }
- (void)showCommandPaletteAction:(id)sender {
    EditorView* view = [self activeEditorView];
    if (view) [view showCommandPaletteAction:sender];
}

- (BOOL)windowShouldClose:(NSWindow *)sender {
    EditorView *v = [self findEditorViewInWindow:sender];
    if (v && v->editor) {
        v->editor->saveCurrentViewState();
        if (!v->editor->checkUnsavedChanges()) return NO;
        v->editor->isDirty = false;
    }
    return YES;
}

- (void)windowWillClose:(NSNotification *)notification {
    CustomWindow *win = (CustomWindow *)notification.object;
    EditorView *v = [self findEditorViewInWindow:win];
    if (v) {
        [v closeAuxiliaryPanelsAndReleaseResources];
    }
    dispatch_async(dispatch_get_main_queue(), ^{
        [self.windows removeObject:win];
    });
}

- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication *)sender {
    NSArray *windowsToClose = [self.windows copy];
    for (CustomWindow *win in windowsToClose) {
        if (![win isVisible] && ![win isMiniaturized]) continue;
        EditorView *v = [self findEditorViewInWindow:win];
        if (v && v->editor) {
            v->editor->saveCurrentViewState();
            if (!v->editor->checkUnsavedChanges()) return NSTerminateCancel;
        }
    }
    return NSTerminateNow;
}

- (EditorView *)findEditorViewInWindow:(NSWindow *)window {
    if (!window) return nil;
    if ([window isKindOfClass:[FindPanel class]]) {
        EditorView *ev = ((FindPanel *)window).editorView;
        if (ev) return ev;
    }
    if (window.sheetParent && window.sheetParent != window) {
        EditorView *ev = [self findEditorViewInWindow:window.sheetParent];
        if (ev) return ev;
    }
    if (window.parentWindow && window.parentWindow != window) {
        EditorView *ev = [self findEditorViewInWindow:window.parentWindow];
        if (ev) return ev;
    }
    NSView *contentView = window.contentView;
    if ([contentView isKindOfClass:[EditorView class]]) {
        return (EditorView *)contentView;
    }
    for (NSView *subview in contentView.subviews) {
        if ([subview isKindOfClass:[EditorView class]]) {
            return (EditorView *)subview;
        }
    }
    return nil;
}
@end

#ifndef MIU_MACOS_TESTING
int main(int argc, const char * argv[]) {
    @autoreleasepool {
        NSApplication *a = [NSApplication sharedApplication];
        static AppDelegate *d = nil;
        d = [AppDelegate new];
        [a setDelegate:d];
        [a run];
    }
    return 0;
}
#endif
