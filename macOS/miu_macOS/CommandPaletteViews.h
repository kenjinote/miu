#pragma once
#import <TargetConditionals.h>
#import "EditorCore.h"

static NSString* MiuPaletteString(const std::string& s) {
    return [[NSString alloc] initWithBytes:s.data() length:s.size() encoding:NSUTF8StringEncoding] ?: @"";
}
static void MiuPreparePalette(Editor* editor) {
    bool japanese = [NSLocale.preferredLanguages.firstObject hasPrefix:@"ja"];
    for (size_t i = 0; i < MiuCore::commandCount; ++i) {
        const auto& c = MiuCore::commandCatalog[i];
        NSString* key = @(c.label);
        NSString* value = [[NSBundle mainBundle] localizedStringForKey:key value:key table:nil];
        if (japanese && [value isEqualToString:key]) value = @(c.japanese);
        editor->commandPalette.labels[i] = value.UTF8String ?: c.label;
    }
    editor->prepareCommandPalette();
}
static NSString* MiuPaletteEmptyMessage(const MiuCore::CommandPalette& p) {
    if (p.mode == MiuCore::PaletteMode::Symbols) return NSLocalizedString(@"Symbol search is not available yet", nil);
    if (p.mode == MiuCore::PaletteMode::InvalidLine) return NSLocalizedString(@"Enter a positive line number", nil);
    return NSLocalizedString(@"No matching commands", nil);
}

#if TARGET_OS_IPHONE
#import <UIKit/UIKit.h>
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
        _queryField.placeholder = NSLocalizedString(@"Search commands…  :line",nil);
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
            badge.font = [UIFont systemFontOfSize:12]; badge.textColor = UIColor.secondaryLabelColor;
            [row addSubview:badge];
            [row addTarget:self action:@selector(rowPressed:) forControlEvents:UIControlEventTouchUpInside];
            [_panel addSubview:row]; [rows addObject:row];
        }
        _rows = rows;
        _emptyLabel = [UILabel new]; _emptyLabel.font = [UIFont systemFontOfSize:14]; _emptyLabel.textColor = UIColor.secondaryLabelColor;
        [_panel addSubview:_emptyLabel];
    }
    return self;
}
- (void)layoutSubviews {
    [super layoutSubviews];
    CGFloat w = MAX(1,MIN(560,self.bounds.size.width-32));
    NSUInteger visible = MAX(1,MIN(8,(NSInteger)((self.bounds.size.height-76)/36)));
    _panel.frame = CGRectMake((self.bounds.size.width-w)/2,8,w,56+visible*36);
    _queryField.frame = CGRectMake(12,8,w-24,36);
    _emptyLabel.frame = CGRectMake(12,52,w-24,36);
    if (!_editor) return;
    auto& p = _editor->commandPalette;
    size_t first = p.firstVisible(visible);
    for (NSUInteger i=0;i<8;++i) {
        UIButton* row = _rows[i]; row.hidden = i>=visible || first+i>=p.count;
        if (row.hidden) continue;
        auto result = p.results[first+i];
        NSString* label = MiuPaletteString(p.label(result.id));
        if (p.mode == MiuCore::PaletteMode::Line) label = [label stringByAppendingFormat:@" %d",p.line];
        const auto* c = MiuCore::commandDescriptor(result.id);
        NSString* title = [label stringByAppendingFormat:@"    %s",c->appleShortcut];
        NSMutableAttributedString* text = [[NSMutableAttributedString alloc] initWithString:label attributes:@{NSFontAttributeName:[UIFont systemFontOfSize:14],NSForegroundColorAttributeName:UIColor.labelColor}];
        for (NSUInteger k=0;k<label.length && k<64;++k) if(result.matchMask & (uint64_t{1}<<k))
            [text addAttributes:@{NSForegroundColorAttributeName:UIColor.systemBlueColor,NSFontAttributeName:[UIFont boldSystemFontOfSize:14]} range:NSMakeRange(k,1)];
        [row setAttributedTitle:text forState:UIControlStateNormal];
        row.backgroundColor = first+i == p.selected ? [UIColor.systemBlueColor colorWithAlphaComponent:0.15] : UIColor.clearColor;
        row.frame = CGRectMake(8,52+i*36,w-16,34);
        UILabel* badge = (UILabel*)[row viewWithTag:5701]; badge.hidden = w<=380;
        badge.text = @(c->appleShortcut); badge.frame = CGRectMake(row.bounds.size.width-116,0,108,34);
        row.contentEdgeInsets = UIEdgeInsetsMake(0,8,0,w>380 ? 124 : 8);
        row.accessibilityLabel = title;
    }
    _emptyLabel.hidden = p.count != 0; _emptyLabel.text = MiuPaletteEmptyMessage(p);
}
- (void)queryChanged {
    if (!_editor) return;
    if (!_queryField.markedTextRange && _queryField.text.length > 128) _queryField.text = [_queryField.text substringToIndex:128];
    _editor->commandPalette.search(_queryField.text.UTF8String ?: ""); [self setNeedsLayout];
}
- (void)close {
    UIView* target = _returnView;
    [self removeFromSuperview]; [target becomeFirstResponder];
}
- (void)execute {
    if (!_editor || _queryField.markedTextRange) return;
    auto& p = _editor->commandPalette; auto id = p.current();
    if (id == MiuCore::CommandId::None) return;
    int line = p.mode == MiuCore::PaletteMode::Line ? p.line : 0;
    auto action = self.onExecute;
    [self close];
    if (action) action(id,line); else _editor->executePaletteCommand(id,line);
}
- (BOOL)textFieldShouldReturn:(UITextField*)field { if (!field.markedTextRange) [self execute]; return NO; }
- (void)rowPressed:(UIButton*)row {
    if (!_editor || _queryField.markedTextRange) return;
    NSUInteger visible = MAX(1,MIN(8,(NSInteger)((self.bounds.size.height-76)/36)));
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
        _queryField.placeholderString = NSLocalizedString(@"Search commands…  :line",nil);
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
    NSUInteger first = p.firstVisible([self visibleRows]);
    if (!p.count) [MiuPaletteEmptyMessage(p) drawAtPoint:NSMakePoint(box.origin.x+12,box.origin.y+56) withAttributes:@{NSFontAttributeName:[NSFont systemFontOfSize:14],NSForegroundColorAttributeName:NSColor.secondaryLabelColor}];
    for (NSUInteger i=0;i<[self visibleRows] && first+i<p.count;++i) {
        auto result = p.results[first+i];
        NSRect row = NSMakeRect(box.origin.x+4,box.origin.y+48+i*32,box.size.width-8,30);
        if (first+i == p.selected) { [[NSColor.controlAccentColor colorWithAlphaComponent:0.18] setFill]; [[NSBezierPath bezierPathWithRoundedRect:row xRadius:5 yRadius:5] fill]; }
        NSString* label = MiuPaletteString(p.label(result.id));
        if (p.mode == MiuCore::PaletteMode::Line) label = [label stringByAppendingFormat:@" %d",p.line];
        NSMutableParagraphStyle* paragraph = [NSMutableParagraphStyle new]; paragraph.lineBreakMode = NSLineBreakByTruncatingTail;
        NSMutableAttributedString* text = [[NSMutableAttributedString alloc] initWithString:label attributes:@{NSFontAttributeName:[NSFont systemFontOfSize:14],NSForegroundColorAttributeName:NSColor.labelColor,NSParagraphStyleAttributeName:paragraph}];
        for (NSUInteger k=0;k<label.length && k<64;++k) if(result.matchMask & (uint64_t{1}<<k))
            [text addAttributes:@{NSForegroundColorAttributeName:NSColor.controlAccentColor,NSFontAttributeName:[NSFont boldSystemFontOfSize:14]} range:NSMakeRange(k,1)];
        CGFloat badge = box.size.width>360 ? 110 : 0;
        [text drawInRect:NSMakeRect(row.origin.x+8,row.origin.y+6,row.size.width-16-badge,22)];
        if (badge) {
            NSString* shortcut = @(MiuCore::commandDescriptor(result.id)->appleShortcut);
            NSDictionary* attrs = @{NSFontAttributeName:[NSFont systemFontOfSize:12],NSForegroundColorAttributeName:NSColor.secondaryLabelColor};
            CGFloat width = [shortcut sizeWithAttributes:attrs].width;
            [shortcut drawAtPoint:NSMakePoint(NSMaxX(row)-width-10,row.origin.y+7) withAttributes:attrs];
        }
    }
}
- (void)controlTextDidChange:(NSNotification*)note {
    if (!_editor) return;
    NSTextView* fieldEditor = (NSTextView*)_queryField.currentEditor;
    if (!fieldEditor.hasMarkedText && _queryField.stringValue.length>128) _queryField.stringValue = [_queryField.stringValue substringToIndex:128];
    _editor->commandPalette.search(_queryField.stringValue.UTF8String ?: ""); [self setNeedsDisplay:YES]; [self setNeedsLayout:YES];
}
- (void)close {
    NSWindow* window = self.window; NSView* target = _returnView;
    [self removeFromSuperview]; [window makeFirstResponder:target];
}
- (void)execute {
    if (!_editor || [(NSTextView*)_queryField.currentEditor hasMarkedText]) return;
    auto& p = _editor->commandPalette; auto id = p.current(); if(id==MiuCore::CommandId::None) return;
    int line = p.mode == MiuCore::PaletteMode::Line ? p.line : 0;
    auto action = self.onExecute; [self close];
    if(action) action(id,line); else _editor->executePaletteCommand(id,line);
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
