#import <UIKit/UIKit.h>

// Keep the input usable on portrait phones; move actions below it when they
// cannot share a row. Re-evaluate after rotation, resizing, or localization.
@interface MiuInputPanelRow : UIStackView
@property(nonatomic) CGFloat minimumInputWidth;
@property(nonatomic, strong) UIView *actionView;
@property(nonatomic, strong) NSLayoutConstraint *inputWidthConstraint;
- (instancetype)initWithInput:(UIView *)input actions:(UIView *)actions;
@end

@implementation MiuInputPanelRow
- (instancetype)initWithInput:(UIView *)input actions:(UIView *)actions {
    self = [super initWithArrangedSubviews:@[input, actions]];
    if (self) {
        self.spacing = 8;
        self.alignment = UIStackViewAlignmentFill;
        self.minimumInputWidth = 160;
        self.actionView = actions;
        self.inputWidthConstraint = [input.widthAnchor constraintEqualToAnchor:self.widthAnchor];
        [input setContentHuggingPriority:UILayoutPriorityDefaultLow forAxis:UILayoutConstraintAxisHorizontal];
        [input setContentCompressionResistancePriority:UILayoutPriorityDefaultLow forAxis:UILayoutConstraintAxisHorizontal];
        [actions setContentHuggingPriority:UILayoutPriorityRequired forAxis:UILayoutConstraintAxisHorizontal];
        [actions setContentCompressionResistancePriority:UILayoutPriorityRequired forAxis:UILayoutConstraintAxisHorizontal];
    }
    return self;
}
- (void)layoutSubviews {
    CGFloat actionWidth = [self.actionView systemLayoutSizeFittingSize:UILayoutFittingCompressedSize].width;
    if (self.bounds.size.width > 0) {
        UILayoutConstraintAxis axis = self.bounds.size.width >= self.minimumInputWidth + self.spacing + actionWidth
            ? UILayoutConstraintAxisHorizontal : UILayoutConstraintAxisVertical;
        if (self.axis != axis) {
            self.inputWidthConstraint.active = NO;
            self.axis = axis;
            self.alignment = axis == UILayoutConstraintAxisVertical ? UIStackViewAlignmentTrailing : UIStackViewAlignmentFill;
            self.inputWidthConstraint.active = axis == UILayoutConstraintAxisVertical;
        }
    }
    [super layoutSubviews];
}
@end
