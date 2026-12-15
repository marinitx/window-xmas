#pragma once
#import <Cocoa/Cocoa.h>

// A little Christmas tree with a star, tuned for an 18 pt template image.
static NSImage* knit_status_icon(void) {
  NSImage* image = [NSImage imageWithSize:NSMakeSize(18, 18) flipped:NO
    drawingHandler:^BOOL(NSRect rect) {
      (void)rect;
      [NSColor.blackColor setFill];

      // three tiers, each a soft triangle overlapping the one below
      const CGFloat tiers[3][3] = {   // top y, base y, half width
        { 14.6, 9.6, 3.6 }, { 12.0, 6.4, 5.2 }, { 9.0, 3.4, 6.8 },
      };
      for (int i = 0; i < 3; i++) {
        NSBezierPath* tier = [NSBezierPath bezierPath];
        tier.lineJoinStyle = NSLineJoinStyleRound;
        tier.lineWidth = 1.0;
        [tier moveToPoint:NSMakePoint(9, tiers[i][0])];
        [tier lineToPoint:NSMakePoint(9 + tiers[i][2], tiers[i][1])];
        [tier curveToPoint:NSMakePoint(9 - tiers[i][2], tiers[i][1])
             controlPoint1:NSMakePoint(9 + tiers[i][2] * 0.4, tiers[i][1] - 0.9)
             controlPoint2:NSMakePoint(9 - tiers[i][2] * 0.4, tiers[i][1] - 0.9)];
        [tier closePath];
        [tier fill];
        [tier stroke];
      }
      // trunk
      [[NSBezierPath bezierPathWithRoundedRect:NSMakeRect(7.6, 0.8, 2.8, 2.4) xRadius:0.6 yRadius:0.6] fill];
      // star
      NSBezierPath* star = [NSBezierPath bezierPath];
      for (int k = 0; k < 10; k++) {
        CGFloat r = (k & 1) ? 0.9 : 2.1, a = M_PI_2 + k * M_PI / 5;
        NSPoint p = NSMakePoint(9 + cos(a) * r, 15.4 + sin(a) * r);
        if (k == 0) [star moveToPoint:p]; else [star lineToPoint:p];
      }
      [star closePath];
      [star fill];
      return YES;
    }];
  image.template = YES;
  image.accessibilityDescription = @"Window Xmas";
  return image;
}
