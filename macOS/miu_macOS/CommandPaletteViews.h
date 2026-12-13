#pragma once
#import <TargetConditionals.h>
#import "EditorCore.h"

static NSString* MiuPaletteString(const std::string& s) {
    return [[NSString alloc] initWithBytes:s.data() length:s.size() encoding:NSUTF8StringEncoding] ?: @"";
}
static bool MiuPaletteIsJapanese(void) {
    return [NSLocale.preferredLanguages.firstObject hasPrefix:@"ja"];
}
static void MiuPreparePalette(Editor* editor) {
    bool japanese = MiuPaletteIsJapanese();
    for (size_t i = 0; i < MiuCore::commandCount; ++i) {
        const auto& c = MiuCore::commandCatalog[i];
        NSString* key = @(c.label);
        NSString* value = [[NSBundle mainBundle] localizedStringForKey:key value:key table:nil];
        if (japanese && [value isEqualToString:key]) value = @(c.japanese);
        editor->commandPalette.labels[i] = value.UTF8String ?: c.label;
    }
    editor->prepareCommandPalette();
}
static void MiuRunPaletteSearch(Editor* editor, const char* rawQuery) {
    if (!editor) return;
    std::string_view q(rawQuery ? rawQuery : "");
    while (!q.empty() && q.front() == ' ') q.remove_prefix(1);
    if (!q.empty() && q.front() == '@') {
        editor->ensurePaletteSymbolsLoaded();
    }
    editor->commandPalette.search(rawQuery ? rawQuery : "", MiuPaletteIsJapanese());
}
static NSString* MiuPaletteEmptyMessage(const MiuCore::CommandPalette& p) {
    if (p.mode == MiuCore::PaletteMode::Symbols) return NSLocalizedString(@"No headings or symbols found", nil);
    if (p.mode == MiuCore::PaletteMode::Languages) return NSLocalizedString(@"No matching languages", nil);
    if (p.mode == MiuCore::PaletteMode::InvalidLine) return NSLocalizedString(@"Enter a positive line number", nil);
    return NSLocalizedString(@"No matching commands", nil);
}

#if TARGET_OS_IPHONE
#import <UIKit/UIKit.h>

static inline CGFloat MiuIOSScaledValue(CGFloat baseValue, UIFontTextStyle textStyle, CGFloat minValue, CGFloat maxValue, UITraitCollection * _Nullable traits) {
    UIFontMetrics *metrics = [UIFontMetrics metricsForTextStyle:textStyle];
    UITraitCollection *effectiveTraits = nil;
    if (traits && ![traits.preferredContentSizeCategory isEqualToString:UIContentSizeCategoryUnspecified]) {
        effectiveTraits = traits;
    } else {
        UITraitCollection *cur = [UITraitCollection currentTraitCollection];
        if (cur && ![cur.preferredContentSizeCategory isEqualToString:UIContentSizeCategoryUnspecified]) {
            effectiveTraits = cur;
        }
    }
    CGFloat scaled = effectiveTraits
        ? [metrics scaledValueForValue:baseValue compatibleWithTraitCollection:effectiveTraits]
        : [metrics scaledValueForValue:baseValue];
    if (scaled < minValue) scaled = minValue;
    if (scaled > maxValue) scaled = maxValue;
    return scaled;
}

static inline UITraitCollection * _Nullable MiuIOSTraitsFromContentSizeNotification(NSNotification * _Nullable note, UITraitCollection * _Nullable fallbackTraits) {
    id rawCat = note.userInfo[UIContentSizeCategoryNewValueKey];
    if ([rawCat isKindOfClass:[NSString class]] && ![(NSString *)rawCat isEqualToString:UIContentSizeCategoryUnspecified]) {
        return [UITraitCollection traitCollectionWithPreferredContentSizeCategory:(UIContentSizeCategory)rawCat];
    }
    return fallbackTraits;
}

static inline UIFont *MiuIOSScaledSystemFont(CGFloat baseSize, UIFontWeight weight, UIFontTextStyle textStyle, CGFloat minSize, CGFloat maxSize, UITraitCollection * _Nullable traits) {
    CGFloat sz = MiuIOSScaledValue(baseSize, textStyle, minSize, maxSize, traits);
    return [UIFont systemFontOfSize:sz weight:weight];
}

static inline CGFloat MiuIOSDefaultEditorFontSize(UITraitCollection * _Nullable traits) {
    CGFloat raw = MiuIOSScaledValue(14.0, UIFontTextStyleBody, 11.0, 36.0, traits);
    return round(raw * 2.0) * 0.5;
}

@interface MiuCommandPaletteView : UIView <UITextFieldDelegate>
@property(nonatomic) Editor* editor;
@property(nonatomic,strong) UITextField* queryField;
@property(nonatomic,strong) UIView* panel;
@property(nonatomic,strong) NSArray<UIButton*>* rows;
@property(nonatomic,strong) UILabel* emptyLabel;
@property(nonatomic,weak) UIView* returnView;
@property(nonatomic,copy) void (^onExecute)(MiuCore::CommandId,int);
@end
@implementation MiuCommandPaletteView
- (instancetype)initWithFrame:(CGRect)frame {
    if ((self = [super initWithFrame:frame])) {
        self.accessibilityViewIsModal = YES;
        _panel = [UIView new]; _panel.backgroundColor = UIColor.secondarySystemBackgroundColor;
        _panel.layer.cornerRadius = 10; _panel.layer.borderWidth = 0.5; _panel.layer.borderColor = UIColor.separatorColor.CGColor;
        [self addSubview:_panel];
        _queryField = [UITextField new]; _queryField.delegate = self;
        _queryField.placeholder = NSLocalizedString(@"Search commands…  :line  @symbol  lang:mode",nil);
        _queryField.accessibilityLabel = NSLocalizedString(@"Command Palette",nil);
        _queryField.autocorrectionType = UITextAutocorrectionTypeNo;
        _queryField.autocapitalizationType = UITextAutocapitalizationTypeNone;
        _queryField.returnKeyType = UIReturnKeyGo;
        [_queryField addTarget:self action:@selector(queryChanged) forControlEvents:UIControlEventEditingChanged];
        [_panel addSubview:_queryField];
        NSMutableArray* rows = [NSMutableArray array];
        for (int i=0;i<8;++i) {
            UIButton* row = [UIButton buttonWithType:UIButtonTypeSystem]; row.tag = i;
            row.contentHorizontalAlignment = UIControlContentHorizontalAlignmentLeft;
            row.titleLabel.lineBreakMode = NSLineBreakByTruncatingTail;
            row.layer.cornerRadius = 5;
            UILabel* badge = [UILabel new]; badge.tag = 5701; badge.textAlignment = NSTextAlignmentRight;
            badge.textColor = UIColor.secondaryLabelColor;
            [row addSubview:badge];
            [row addTarget:self action:@selector(rowPressed:) forControlEvents:UIControlEventTouchUpInside];
            [_panel addSubview:row]; [rows addObject:row];
        }
        _rows = rows;
        _emptyLabel = [UILabel new]; _emptyLabel.textColor = UIColor.secondaryLabelColor;
        [_panel addSubview:_emptyLabel];
        [self applyDynamicTypeFonts];
        [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(onContentSizeCategoryChanged:) name:UIContentSizeCategoryDidChangeNotification object:nil];
    }
    return self;
}
- (void)dealloc {
    [[NSNotificationCenter defaultCenter] removeObserver:self];
}
- (void)onContentSizeCategoryChanged:(NSNotification*)note {
    [self applyDynamicTypeFontsWithTraits:MiuIOSTraitsFromContentSizeNotification(note, self.traitCollection)];
    [self setNeedsLayout];
}
- (void)traitCollectionDidChange:(UITraitCollection *)previousTraitCollection {
    [super traitCollectionDidChange:previousTraitCollection];
    if (!previousTraitCollection || ![self.traitCollection.preferredContentSizeCategory isEqualToString:previousTraitCollection.preferredContentSizeCategory]) {
        [self applyDynamicTypeFontsWithTraits:self.traitCollection];
        [self setNeedsLayout];
    }
}
- (void)applyDynamicTypeFonts {
    [self applyDynamicTypeFontsWithTraits:self.traitCollection];
}
- (void)applyDynamicTypeFontsWithTraits:(UITraitCollection *)traits {
    _queryField.font = MiuIOSScaledSystemFont(15.0, UIFontWeightRegular, UIFontTextStyleBody, 13.0, 23.0, traits);
    _emptyLabel.font = MiuIOSScaledSystemFont(14.0, UIFontWeightRegular, UIFontTextStyleBody, 12.0, 22.0, traits);
    UIFont *badgeFont = MiuIOSScaledSystemFont(12.0, UIFontWeightRegular, UIFontTextStyleCaption1, 10.5, 18.0, traits);
    for (UIButton *row in _rows) {
        UILabel *badge = (UILabel *)[row viewWithTag:5701];
        if (badge) badge.font = badgeFont;
    }
}
- (void)getLayoutMetricsWithQueryH:(CGFloat*)outQueryH rowStep:(CGFloat*)outRowStep topRowsY:(CGFloat*)outTopRowsY visibleCount:(NSUInteger*)outVisible {
    UITraitCollection *traits = self.traitCollection;
    UIFont *qFont = _queryField.font ?: MiuIOSScaledSystemFont(15.0, UIFontWeightRegular, UIFontTextStyleBody, 13.0, 23.0, traits);
    UIFont *rFont = MiuIOSScaledSystemFont(14.0, UIFontWeightRegular, UIFontTextStyleBody, 12.0, 22.0, traits);
    CGFloat queryH = MAX(36.0, ceil(qFont.lineHeight + 16.0));
    CGFloat rowStep = MAX(36.0, ceil(rFont.lineHeight + 17.0));
    CGFloat topRowsY = 8.0 + queryH + 8.0;
    CGFloat availH = self.bounds.size.height - (topRowsY + 24.0);
    NSInteger rawVis = (NSInteger)(availH / rowStep);
    NSUInteger visible = (NSUInteger)MAX((NSInteger)1, MIN((NSInteger)8, rawVis));
    if (outQueryH) *outQueryH = queryH;
    if (outRowStep) *outRowStep = rowStep;
    if (outTopRowsY) *outTopRowsY = topRowsY;
    if (outVisible) *outVisible = visible;
}
- (void)layoutSubviews {
    [super layoutSubviews];
    [self applyDynamicTypeFonts];
    CGFloat w = MAX(1,MIN(560,self.bounds.size.width-32));
    CGFloat queryH = 36.0, rowStep = 36.0, topRowsY = 52.0;
    NSUInteger visible = 1;
    [self getLayoutMetricsWithQueryH:&queryH rowStep:&rowStep topRowsY:&topRowsY visibleCount:&visible];
    _panel.frame = CGRectMake((self.bounds.size.width-w)/2,8,w,topRowsY+4+visible*rowStep);
    _queryField.frame = CGRectMake(12,8,w-24,queryH);
    _emptyLabel.frame = CGRectMake(12,topRowsY,w-24,rowStep);
    if (!_editor) return;
    UITraitCollection *traits = self.traitCollection;
    UIFont *rowFont = MiuIOSScaledSystemFont(14.0, UIFontWeightRegular, UIFontTextStyleBody, 12.0, 22.0, traits);
    UIFont *rowBoldFont = MiuIOSScaledSystemFont(14.0, UIFontWeightBold, UIFontTextStyleBody, 12.0, 22.0, traits);
    UIFont *badgeFont = MiuIOSScaledSystemFont(12.0, UIFontWeightRegular, UIFontTextStyleCaption1, 10.5, 18.0, traits);
    CGFloat badgeW = ceil(badgeFont.pointSize * 9.0);
    BOOL showBadge = (w > (272.0 + badgeW));
    CGFloat rowH = rowStep - 2.0;
    auto& p = _editor->commandPalette;
    bool ja = MiuPaletteIsJapanese();
    size_t first = p.firstVisible(visible);
    for (NSUInteger i=0;i<8;++i) {
        UIButton* row = _rows[i]; row.hidden = i>=visible || first+i>=p.count;
        if (row.hidden) continue;
        size_t idx = first + i;
        auto result = p.results[idx];
        NSString* label = MiuPaletteString(p.resultLabel(idx, ja));
        NSString* badgeStr = MiuPaletteString(p.resultBadge(idx, true));
        NSString* title = badgeStr.length > 0 ? [label stringByAppendingFormat:@"    %@", badgeStr] : label;
        NSMutableAttributedString* text = [[NSMutableAttributedString alloc] initWithString:label attributes:@{NSFontAttributeName:rowFont,NSForegroundColorAttributeName:UIColor.labelColor}];
        for (NSUInteger k=0;k<label.length && k<64;++k) if(result.matchMask & (uint64_t{1}<<k))
            [text addAttributes:@{NSForegroundColorAttributeName:UIColor.systemBlueColor,NSFontAttributeName:rowBoldFont} range:NSMakeRange(k,1)];
        [row setAttributedTitle:text forState:UIControlStateNormal];
        row.backgroundColor = idx == p.selected ? [UIColor.systemBlueColor colorWithAlphaComponent:0.15] : UIColor.clearColor;
        row.frame = CGRectMake(8,topRowsY+i*rowStep,w-16,rowH);
        UILabel* badge = (UILabel*)[row viewWithTag:5701]; badge.hidden = !showBadge;
        badge.font = badgeFont;
        badge.text = badgeStr; badge.frame = CGRectMake(row.bounds.size.width-(badgeW+8),0,badgeW,rowH);
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
        row.contentEdgeInsets = UIEdgeInsetsMake(0,8,0,showBadge ? (badgeW+16) : 8);
#pragma clang diagnostic pop
        row.accessibilityLabel = title;
    }
    _emptyLabel.hidden = p.count != 0; _emptyLabel.text = MiuPaletteEmptyMessage(p);
}
- (void)queryChanged {
    if (!_editor) return;
    if (!_queryField.markedTextRange && _queryField.text.length > 128) _queryField.text = [_queryField.text substringToIndex:128];
    MiuRunPaletteSearch(_editor, _queryField.text.UTF8String ?: ""); [self setNeedsLayout];
}
- (void)close {
    UIView* target = _returnView;
    [self removeFromSuperview]; [target becomeFirstResponder];
}
- (void)enterSubMode:(NSString*)prefix {
    _queryField.text = prefix;
    MiuRunPaletteSearch(_editor, prefix.UTF8String);
    UITextPosition* endPos = _queryField.endOfDocument;
    if (endPos) _queryField.selectedTextRange = [_queryField textRangeFromPosition:endPos toPosition:endPos];
    [self setNeedsLayout];
}
- (void)execute {
    if (!_editor || _queryField.markedTextRange) return;
    auto& p = _editor->commandPalette; auto id = p.current();
    if (id == MiuCore::CommandId::None) return;
    if (p.mode == MiuCore::PaletteMode::Commands) {
        if (id == MiuCore::CommandId::ChangeLanguageMode) { [self enterSubMode:@"lang:"]; return; }
        if (id == MiuCore::CommandId::GoToSymbol) { [self enterSubMode:@"@"]; return; }
    }
    int aux = p.currentAuxArg();
    auto action = self.onExecute;
    [self close];
    if (action) action(id,aux); else _editor->executePaletteCommand(id,aux);
}
- (BOOL)textFieldShouldReturn:(UITextField*)field { if (!field.markedTextRange) [self execute]; return NO; }
- (void)rowPressed:(UIButton*)row {
    if (!_editor || _queryField.markedTextRange) return;
    NSUInteger visible = 1;
    [self getLayoutMetricsWithQueryH:NULL rowStep:NULL topRowsY:NULL visibleCount:&visible];
    _editor->commandPalette.selected = _editor->commandPalette.firstVisible(visible)+row.tag;
    [self execute];
}
- (void)touchesBegan:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
    if (!CGRectContainsPoint(_panel.frame, [touches.anyObject locationInView:self])) [self close];
}
- (NSArray<UIKeyCommand*>*)keyCommands {
    if (_queryField.markedTextRange) return @[];
    NSMutableArray* commands = [NSMutableArray array];
    for (NSString* input in @[UIKeyInputUpArrow,UIKeyInputDownArrow,UIKeyInputEscape]) {
        UIKeyCommand* command = [UIKeyCommand keyCommandWithInput:input modifierFlags:0 action:@selector(paletteKey:)];
        command.wantsPriorityOverSystemBehavior = YES; [commands addObject:command];
    }
    [commands addObject:[UIKeyCommand keyCommandWithInput:@"p" modifierFlags:UIKeyModifierCommand|UIKeyModifierShift action:@selector(close)]];
    return commands;
}
- (void)paletteKey:(UIKeyCommand*)key {
    if (_queryField.markedTextRange || !_editor) return;
    if ([key.input isEqualToString:UIKeyInputEscape]) { [self close]; return; }
    _editor->commandPalette.move([key.input isEqualToString:UIKeyInputUpArrow] ? -1 : 1); [self setNeedsLayout];
}
@end
#else
#import <Cocoa/Cocoa.h>
@interface MiuCommandPaletteView : NSView <NSTextFieldDelegate>
@property(nonatomic) Editor* editor;
@property(nonatomic,strong) NSTextField* queryField;
@property(nonatomic,weak) NSView* returnView;
@property(nonatomic,copy) void (^onExecute)(MiuCore::CommandId,int);
@end
@implementation MiuCommandPaletteView
- (BOOL)isFlipped { return YES; }
- (instancetype)initWithFrame:(NSRect)frame {
    if ((self = [super initWithFrame:frame])) {
        self.autoresizingMask = NSViewWidthSizable|NSViewHeightSizable;
        _queryField = [[NSTextField alloc] initWithFrame:NSZeroRect];
        _queryField.delegate = self; _queryField.font = [NSFont systemFontOfSize:16];
        _queryField.placeholderString = NSLocalizedString(@"Search commands…  :line  @symbol  lang:mode",nil);
        _queryField.accessibilityLabel = NSLocalizedString(@"Command Palette",nil);
        _queryField.bordered = NO; _queryField.drawsBackground = NO;
        [self addSubview:_queryField];
    }
    return self;
}
- (NSUInteger)visibleRows { return MAX(1,MIN(8,(NSInteger)((self.bounds.size.height-100)/32))); }
- (NSRect)panelRect {
    CGFloat w = MAX(1,MIN(560,self.bounds.size.width-32));
    return NSMakeRect((self.bounds.size.width-w)/2,40,w,52+MAX((size_t)1,MIN([self visibleRows],_editor ? _editor->commandPalette.count : 0))*32);
}
- (void)layout {
    [super layout]; NSRect box = [self panelRect];
    _queryField.frame = NSMakeRect(box.origin.x+12,box.origin.y+10,box.size.width-24,28);
}
- (void)drawRect:(NSRect)dirty {
    if (!_editor) return;
    NSRect box = [self panelRect];
    [NSColor.windowBackgroundColor setFill]; [[NSBezierPath bezierPathWithRoundedRect:box xRadius:10 yRadius:10] fill];
    [NSColor.separatorColor setStroke]; [[NSBezierPath bezierPathWithRoundedRect:box xRadius:10 yRadius:10] stroke];
    auto& p = _editor->commandPalette;
    bool ja = MiuPaletteIsJapanese();
    NSUInteger first = p.firstVisible([self visibleRows]);
    if (!p.count) [MiuPaletteEmptyMessage(p) drawAtPoint:NSMakePoint(box.origin.x+12,box.origin.y+56) withAttributes:@{NSFontAttributeName:[NSFont systemFontOfSize:14],NSForegroundColorAttributeName:NSColor.secondaryLabelColor}];
    for (NSUInteger i=0;i<[self visibleRows] && first+i<p.count;++i) {
        size_t idx = first + i;
        auto result = p.results[idx];
        NSRect row = NSMakeRect(box.origin.x+4,box.origin.y+48+i*32,box.size.width-8,30);
        if (idx == p.selected) { [[NSColor.controlAccentColor colorWithAlphaComponent:0.18] setFill]; [[NSBezierPath bezierPathWithRoundedRect:row xRadius:5 yRadius:5] fill]; }
        NSString* label = MiuPaletteString(p.resultLabel(idx, ja));
        NSMutableParagraphStyle* paragraph = [NSMutableParagraphStyle new]; paragraph.lineBreakMode = NSLineBreakByTruncatingTail;
        NSMutableAttributedString* text = [[NSMutableAttributedString alloc] initWithString:label attributes:@{NSFontAttributeName:[NSFont systemFontOfSize:14],NSForegroundColorAttributeName:NSColor.labelColor,NSParagraphStyleAttributeName:paragraph}];
        for (NSUInteger k=0;k<label.length && k<64;++k) if(result.matchMask & (uint64_t{1}<<k))
            [text addAttributes:@{NSForegroundColorAttributeName:NSColor.controlAccentColor,NSFontAttributeName:[NSFont boldSystemFontOfSize:14]} range:NSMakeRange(k,1)];
        CGFloat badge = box.size.width>360 ? 116 : 0;
        [text drawInRect:NSMakeRect(row.origin.x+8,row.origin.y+6,row.size.width-16-badge,22)];
        if (badge) {
            NSString* badgeStr = MiuPaletteString(p.resultBadge(idx, true));
            if (badgeStr.length > 0) {
                NSDictionary* attrs = @{NSFontAttributeName:[NSFont systemFontOfSize:12],NSForegroundColorAttributeName:NSColor.secondaryLabelColor};
                CGFloat width = [badgeStr sizeWithAttributes:attrs].width;
                [badgeStr drawAtPoint:NSMakePoint(NSMaxX(row)-width-10,row.origin.y+7) withAttributes:attrs];
            }
        }
    }
}
- (void)controlTextDidChange:(NSNotification*)note {
    if (!_editor) return;
    NSTextView* fieldEditor = (NSTextView*)_queryField.currentEditor;
    if (!fieldEditor.hasMarkedText && _queryField.stringValue.length>128) _queryField.stringValue = [_queryField.stringValue substringToIndex:128];
    MiuRunPaletteSearch(_editor, _queryField.stringValue.UTF8String ?: ""); [self setNeedsDisplay:YES]; [self setNeedsLayout:YES];
}
- (void)close {
    NSWindow* window = self.window; NSView* target = _returnView;
    [self removeFromSuperview]; [window makeFirstResponder:target];
}
- (void)enterSubMode:(NSString*)prefix {
    _queryField.stringValue = prefix;
    MiuRunPaletteSearch(_editor, prefix.UTF8String);
    NSText* fe = _queryField.currentEditor;
    if (fe) [fe setSelectedRange:NSMakeRange(prefix.length, 0)];
    [self setNeedsDisplay:YES]; [self setNeedsLayout:YES];
}
- (void)execute {
    if (!_editor || [(NSTextView*)_queryField.currentEditor hasMarkedText]) return;
    auto& p = _editor->commandPalette; auto id = p.current(); if(id==MiuCore::CommandId::None) return;
    if (p.mode == MiuCore::PaletteMode::Commands) {
        if (id == MiuCore::CommandId::ChangeLanguageMode) { [self enterSubMode:@"lang:"]; return; }
        if (id == MiuCore::CommandId::GoToSymbol) { [self enterSubMode:@"@"]; return; }
    }
    int aux = p.currentAuxArg();
    auto action = self.onExecute; [self close];
    if(action) action(id,aux); else _editor->executePaletteCommand(id,aux);
}
- (BOOL)control:(NSControl*)control textView:(NSTextView*)view doCommandBySelector:(SEL)selector {
    if (view.hasMarkedText) return NO;
    if(selector==@selector(cancelOperation:)) { [self close]; return YES; }
    if(selector==@selector(insertNewline:)) { [self execute]; return YES; }
    if(selector==@selector(moveUp:) || selector==@selector(moveDown:) || selector==@selector(pageUp:) || selector==@selector(pageDown:)) {
        _editor->commandPalette.move(selector==@selector(moveUp:) ? -1 : selector==@selector(moveDown:) ? 1 : selector==@selector(pageUp:) ? -8 : 8); [self setNeedsDisplay:YES]; return YES;
    }
    return NO;
}
- (void)mouseDown:(NSEvent*)event {
    NSPoint p = [self convertPoint:event.locationInWindow fromView:nil]; NSRect box = [self panelRect];
    if (!NSPointInRect(p,box)) { [self close]; return; }
    if(p.y>=box.origin.y+48 && _editor) {
        size_t index = _editor->commandPalette.firstVisible([self visibleRows])+(size_t)((p.y-box.origin.y-48)/32);
        if(index<_editor->commandPalette.count) { _editor->commandPalette.selected=index; [self execute]; }
    }
}
- (void)scrollWheel:(NSEvent*)event {
    if (_editor) { _editor->commandPalette.move(event.scrollingDeltaY>0 ? -1 : 1); [self setNeedsDisplay:YES]; }
}
@end
#endif
