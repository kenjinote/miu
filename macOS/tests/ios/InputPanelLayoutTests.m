@import XCTest;
#import "../../miu_iOS/ViewController.h"

@interface UIView (MiuLayoutTesting)
- (void)showCommandPaletteAction:(id)sender;
- (void)execute;
@end

@interface InputPanelLayoutTests : XCTestCase
@property(nonatomic, strong) UIWindow *window;
@property(nonatomic, strong) ViewController *controller;
@end

@implementation InputPanelLayoutTests
- (void)setUp {
    [super setUp];
    self.continueAfterFailure = NO;
    UIWindowScene *scene = (UIWindowScene *)UIApplication.sharedApplication.connectedScenes.anyObject;
    self.window = [[UIWindow alloc] initWithWindowScene:scene];
    self.controller = [[ViewController alloc] init];
    self.window.rootViewController = self.controller;
    [self.window makeKeyAndVisible];
    [self.controller loadViewIfNeeded];
    [self settle];
}
- (void)tearDown {
    [self.window.windowScene requestGeometryUpdateWithPreferences:[[UIWindowSceneGeometryPreferencesIOS alloc] initWithInterfaceOrientations:UIInterfaceOrientationMaskPortrait] errorHandler:nil];
    [self.window endEditing:YES];
    self.window.hidden = YES;
    self.window.rootViewController = nil;
    self.controller = nil;
    self.window = nil;
    [super tearDown];
}
- (void)settle {
    NSDate *until = [NSDate dateWithTimeIntervalSinceNow:0.35];
    while (until.timeIntervalSinceNow > 0) {
        [NSRunLoop.mainRunLoop runMode:NSDefaultRunLoopMode beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.02]];
    }
    [self.controller.view layoutIfNeeded];
}
- (void)command:(NSString *)selector {
    UIView *editor = [self.controller valueForKey:@"editorView"];
    XCTAssertTrue([UIApplication.sharedApplication sendAction:NSSelectorFromString(selector) to:editor from:nil forEvent:nil]);
    [self settle];
}
- (void)checkField:(NSString *)name container:(NSString *)containerName {
    UITextField *field = [self.controller valueForKey:name];
    UIView *panel = [self.controller valueForKey:containerName];
    XCTAssertFalse(panel.hidden);
    CGRect rect = [field convertRect:field.bounds toView:self.controller.view];
    CGRect panelRect = [panel convertRect:panel.bounds toView:self.controller.view];
    [self snapshot:[@"geometry-" stringByAppendingString:name]];
    XCTAssertGreaterThanOrEqual(rect.size.width, 120.0, @"%@ must remain usable: %@", name, NSStringFromCGRect(rect));
    XCTAssertGreaterThanOrEqual(rect.size.height, 32.0, @"%@ height: %@", name, NSStringFromCGRect(rect));
    XCTAssertTrue(CGRectContainsRect(CGRectInset(panelRect, -1, -1), rect), @"%@ outside panel: %@ / %@", name, NSStringFromCGRect(rect), NSStringFromCGRect(panelRect));
    XCTAssertTrue(CGRectContainsRect(CGRectInset(self.controller.view.bounds, -1, -1), panelRect), @"panel outside screen: %@", NSStringFromCGRect(panelRect));
    XCTAssertFalse(field.hasAmbiguousLayout, @"%@ has ambiguous layout", name);
}
- (UIView *)paletteIn:(UIView *)view {
    if ([NSStringFromClass(view.class) isEqualToString:@"MiuCommandPaletteView"]) return view;
    for (UIView *child in view.subviews) {
        UIView *found = [self paletteIn:child];
        if (found) return found;
    }
    return nil;
}
- (void)testCommandsFromPaletteTransferFocus {
    for (NSString *query in @[@"find", @"replace", @"goto line"]) {
        UIView *editor = [self.controller valueForKey:@"editorView"];
        [editor showCommandPaletteAction:nil];
        [self settle];
        UIView *palette = [self paletteIn:self.controller.view];
        XCTAssertNotNil(palette);
        UITextField *queryField = [palette valueForKey:@"queryField"];
        queryField.text = query;
        [queryField sendActionsForControlEvents:UIControlEventEditingChanged];
        [palette execute];
        [self settle];
        XCTAssertNil(palette.superview);
        NSString *field = [query isEqualToString:@"goto line"] ? @"goToLineField" : @"searchField";
        NSString *panel = [query isEqualToString:@"goto line"] ? @"goToLineContainer" : @"searchContainer";
        [self checkField:field container:panel];
        XCTAssertTrue([[self.controller valueForKey:field] isFirstResponder]);
    }
}
- (void)snapshot:(NSString *)name {
    UIGraphicsImageRenderer *renderer = [[UIGraphicsImageRenderer alloc] initWithSize:self.controller.view.bounds.size];
    UIImage *image = [renderer imageWithActions:^(UIGraphicsImageRendererContext *context) {
        [self.controller.view drawViewHierarchyInRect:self.controller.view.bounds afterScreenUpdates:YES];
    }];
    XCTAttachment *attachment = [XCTAttachment attachmentWithImage:image];
    attachment.name = name;
    attachment.lifetime = XCTAttachmentLifetimeKeepAlways;
    [self addAttachment:attachment];
}
- (void)testPortraitCommandsAndPanelSwitching {
    [self command:@"cmdFind:"];
    [self checkField:@"searchField" container:@"searchContainer"];
    XCTAssertTrue([[self.controller valueForKey:@"searchField"] isFirstResponder]);
    [self snapshot:@"portrait-find"];
    [self command:@"cmdReplace:"];
    [self checkField:@"searchField" container:@"searchContainer"];
    [self checkField:@"replaceField" container:@"searchContainer"];
    [self snapshot:@"portrait-replace"];
    [self command:@"cmdGoToLine:"];
    [self checkField:@"goToLineField" container:@"goToLineContainer"];
    XCTAssertTrue([[self.controller valueForKey:@"goToLineField"] isFirstResponder]);
    XCTAssertTrue([[self.controller valueForKey:@"searchContainer"] isHidden]);
    [self snapshot:@"portrait-go-to-line"];
    [self command:@"cmdFind:"];
    XCTAssertTrue([[self.controller valueForKey:@"goToLineContainer"] isHidden]);
    [self checkField:@"searchField" container:@"searchContainer"];
}
- (void)testNarrowWidthsAndLongInput {
    for (NSNumber *width in @[@320, @375, @390, @430, @768]) {
        self.window.frame = CGRectMake(0, 0, width.doubleValue, 844);
        [self settle];
        [self command:@"cmdReplace:"];
        UITextField *search = [self.controller valueForKey:@"searchField"];
        UITextField *replace = [self.controller valueForKey:@"replaceField"];
        search.text = @"日本語の長い検索文字列と絵文字🔎を入力しても入力欄が潰れないことを確認する";
        replace.text = @"Eine sehr lange Ersetzung mit mehreren Wörtern";
        [self settle];
        [self checkField:@"searchField" container:@"searchContainer"];
        [self checkField:@"replaceField" container:@"searchContainer"];
        [self command:@"cmdGoToLine:"];
        [self checkField:@"goToLineField" container:@"goToLineContainer"];
    }
}
- (void)testRotationKeepsInputsVisible {
    [self command:@"cmdReplace:"];
    for (NSNumber *mask in @[@(UIInterfaceOrientationMaskLandscapeRight), @(UIInterfaceOrientationMaskPortrait)]) {
        UIInterfaceOrientationMask desired = mask.unsignedIntegerValue;
        [self.controller setNeedsUpdateOfSupportedInterfaceOrientations];
        [self.window.windowScene requestGeometryUpdateWithPreferences:[[UIWindowSceneGeometryPreferencesIOS alloc] initWithInterfaceOrientations:desired]
            errorHandler:^(NSError *error) { XCTFail(@"Rotation failed: %@", error); }];
        NSDate *until = [NSDate dateWithTimeIntervalSinceNow:2];
        while (until.timeIntervalSinceNow > 0) [self settle];
        BOOL landscape = UIInterfaceOrientationIsLandscape(self.window.windowScene.interfaceOrientation);
        XCTAssertEqual(landscape, desired == UIInterfaceOrientationMaskLandscapeRight);
        [self checkField:@"searchField" container:@"searchContainer"];
        [self checkField:@"replaceField" container:@"searchContainer"];
        [self snapshot:landscape ? @"landscape-replace" : @"portrait-after-rotation"];
    }
}
@end
