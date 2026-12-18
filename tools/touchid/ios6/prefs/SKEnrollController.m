/*
 * Skeuse - iOS 6.1.4 on iPhone SE (1st gen, A9).
 * Copyright (C) 2026  KiwiOnGit
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#import "SKEnrollController.h"
#import "SKFingerprintView.h"
#import "../common/SKTouchIDClient.h"
#import <AudioToolbox/AudioToolbox.h>

@interface SKEnrollController () {
    SKTouchIDClient *_client; SKFingerprintView *_print; UILabel *_title, *_body, *_hint; UIButton *_continue;
    int _scans; CGFloat _progress; BOOL _done, _edges;
}
@end

// DarkSix (dark-mode tweak) rewrites setBackgroundColor:/setTextColor: in Settings. This screen should stay light
// like the real enrollment screen, so the background and the text are drawn here instead of set as colors.
// Is DarkSix installed and turned on for Settings? (its switches: com.example.darksix enabled + app_com.apple.Preferences)
static BOOL SKDarkSixActive(void) {
    if (![[NSFileManager defaultManager] fileExistsAtPath:@"/Library/MobileSubstrate/DynamicLibraries/DarkSix.dylib"]) return NO;
    CFPreferencesAppSynchronize(CFSTR("com.example.darksix"));
    BOOL on = YES;
    CFStringRef keys[2] = { CFSTR("enabled"), CFSTR("app_com.apple.Preferences") };
    for (int i = 0; i < 2; i++) {
        CFPropertyListRef v = CFPreferencesCopyAppValue(keys[i], CFSTR("com.example.darksix"));
        if (v) { if (CFGetTypeID(v) == CFBooleanGetTypeID() && !CFBooleanGetValue((CFBooleanRef)v)) on = NO;
                 else if (CFGetTypeID(v) == CFNumberGetTypeID() && ![(NSNumber *)v boolValue]) on = NO;
                 CFRelease(v); }
    }
    return on;
}
static BOOL gDark;

@interface SKLightBackgroundView : UIView
@end
@implementation SKLightBackgroundView
// iOS 6 Settings pinstripes, drawn with plain fills (the system pattern colour comes out black here).
- (void)drawRect:(CGRect)r {
    CGContextRef c = UIGraphicsGetCurrentContext();
    CGContextSetRGBFillColor(c, 197/255.0, 204/255.0, 212/255.0, 1);
    CGContextFillRect(c, r);
    CGContextSetRGBFillColor(c, 203/255.0, 210/255.0, 216/255.0, 1);
    for (CGFloat x = floor(r.origin.x / 7) * 7; x < CGRectGetMaxX(r); x += 7)
        CGContextFillRect(c, CGRectMake(x + 3, r.origin.y, 4, r.size.height));
}
@end

@interface SKLabel : UILabel { UIColor *_ink; }
- (void)setInk:(UIColor *)c;
@end
@implementation SKLabel
- (void)setInk:(UIColor *)c { [_ink release]; _ink = [c retain]; [self setNeedsDisplay]; }
- (void)dealloc { [_ink release]; [super dealloc]; }
- (void)drawTextInRect:(CGRect)r {
    CGContextRef c = UIGraphicsGetCurrentContext();
    CGSize sz = [self.text sizeWithFont:self.font constrainedToSize:CGSizeMake(r.size.width, r.size.height) lineBreakMode:NSLineBreakByWordWrapping];
    CGRect t = CGRectMake(r.origin.x, r.origin.y + floor((r.size.height - sz.height) / 2), r.size.width, sz.height);
    // iOS 6 engraved text: white highlight below on light backgrounds, dark shadow above on dark ones
    CGContextSetShadowWithColor(c, gDark ? CGSizeMake(0, -1) : CGSizeMake(0, 1), 0,
                                (gDark ? [UIColor colorWithWhite:0 alpha:0.8] : [UIColor colorWithWhite:1 alpha:0.9]).CGColor);
    CGContextSetFillColorWithColor(c, (_ink ?: [UIColor blackColor]).CGColor);
    [self.text drawInRect:t withFont:self.font lineBreakMode:NSLineBreakByWordWrapping alignment:NSTextAlignmentCenter];
}
@end

static UILabel *SKEngravedLabel(CGRect f, UIFont *font, UIColor *color, int lines) {
    SKLabel *l = [[SKLabel alloc] initWithFrame:f];
    l.font = font; l.numberOfLines = lines; l.opaque = NO;
    l.backgroundColor = [UIColor clearColor];   // iOS 6 labels default to an opaque background
    [l setInk:color];
    l.autoresizingMask = UIViewAutoresizingFlexibleWidth;
    return l;
}

@implementation SKEnrollController
@synthesize fingerName = _fingerName, onFinish = _onFinish;

- (void)loadView {
    gDark = SKDarkSixActive();
    CGRect frame = [[UIScreen mainScreen] applicationFrame];
    UIView *v;
    if (gDark) {   // let DarkSix turn the pinstripes into its dark Settings background, same as every other Settings page
        v = [[[UIView alloc] initWithFrame:frame] autorelease];
        v.backgroundColor = [UIColor groupTableViewBackgroundColor];
    } else {
        v = [[[SKLightBackgroundView alloc] initWithFrame:frame] autorelease];
        v.opaque = YES;
    }
    UIColor *titleInk = gDark ? [UIColor colorWithWhite:0.95 alpha:1] : [UIColor colorWithRed:0.20 green:0.23 blue:0.29 alpha:1];
    UIColor *bodyInk = gDark ? [UIColor colorWithWhite:0.70 alpha:1] : [UIColor colorWithRed:0.30 green:0.34 blue:0.42 alpha:1];
    v.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    CGFloat W = v.bounds.size.width, H = v.bounds.size.height - 44;
    BOOL tall = H > 440;

    _title = SKEngravedLabel(CGRectMake(15, tall ? 26 : 14, W - 30, 30), [UIFont boldSystemFontOfSize:22], titleInk, 1);
    [v addSubview:_title];
    _body = SKEngravedLabel(CGRectMake(25, CGRectGetMaxY(_title.frame) + 4, W - 50, 40), [UIFont systemFontOfSize:15], bodyInk, 2);
    [v addSubview:_body];

    CGFloat gh = tall ? 250 : 200;
    _print = [[SKFingerprintView alloc] initWithFrame:CGRectMake((W - gh * 0.8) / 2, CGRectGetMaxY(_body.frame) + (tall ? 30 : 16), gh * 0.8, gh)];
    _print.autoresizingMask = UIViewAutoresizingFlexibleLeftMargin | UIViewAutoresizingFlexibleRightMargin;
    if (gDark) _print.ridgeColor = [UIColor colorWithWhite:0.38 alpha:1];
    [v addSubview:_print];

    _hint = SKEngravedLabel(CGRectMake(15, CGRectGetMaxY(_print.frame) + 12, W - 30, 20), [UIFont boldSystemFontOfSize:14], bodyInk, 1);
    [v addSubview:_hint];

    _continue = [[UIButton buttonWithType:UIButtonTypeRoundedRect] retain];
    _continue.frame = CGRectMake(10, H - 64, W - 20, 45);
    _continue.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleTopMargin;
    [_continue setTitle:@"Continue" forState:UIControlStateNormal];
    _continue.titleLabel.font = [UIFont boldSystemFontOfSize:17];
    [_continue addTarget:self action:@selector(finishTapped) forControlEvents:UIControlEventTouchUpInside];
    _continue.hidden = YES;
    [v addSubview:_continue];

    self.view = v;
    self.title = @"Touch ID";
    self.navigationItem.leftBarButtonItem = [[[UIBarButtonItem alloc] initWithBarButtonSystemItem:UIBarButtonSystemItemCancel
                                                                                           target:self action:@selector(cancelTapped)] autorelease];
    [self showTitle:@"Place Your Finger" body:@"Lift and rest your finger on the Home button repeatedly."];
}

- (void)showTitle:(NSString *)t body:(NSString *)b { _title.text = t; _body.text = b; }

- (void)viewDidAppear:(BOOL)animated {
    [super viewDidAppear:animated];
    if (_client) return;
    _client = [[SKTouchIDClient alloc] init];
    __block SKEnrollController *me = self;   // MRC: __block keeps the blocks from retaining self
    _client.onLine = ^(NSString *line) { [me handle:line]; };
    _client.onDisconnect = ^{ if (!me->_done) [me failWith:@"Touch ID stopped responding. Try again."]; };
    if (![_client connect]) { [self failWith:@"Touch ID is not available right now."]; return; }
    [_client send:@"ENROLL"];
}

- (void)handle:(NSString *)line {
    NSArray *f = [line componentsSeparatedByString:@" "];
    NSString *k = [f objectAtIndex:0];
    if ([k isEqualToString:@"FINGER_ON"]) { _print.pulsing = YES; _hint.text = @""; }
    else if ([k isEqualToString:@"FINGER_OFF"]) { _print.pulsing = NO; }
    else if ([k isEqualToString:@"ENROLL_STATUS"] && f.count > 1) {
        int code = [[f objectAtIndex:1] intValue];
        if (code == 78) _hint.text = @"Rest your finger a little longer.";
        else if (code == 74) _hint.text = @"Lift your finger.";
        else if (code == 95) { _scans++; AudioServicesPlaySystemSound(1104); [self updateGlyph]; }   // accepted scan
    }
    else if ([k isEqualToString:@"ENROLL_PROGRESS"] && f.count > 1) {
        // iOS 10 BiometricKit on this sensor reports 0..255 (255 = template complete; seen 97, 114, 157 ... 255).
        long p = [[f objectAtIndex:1] longLongValue];
        CGFloat frac = p / 255.0;
        if (frac > _progress) _progress = frac;   // never go backwards
        [self updateGlyph];
    }
    else if ([k isEqualToString:@"ENROLL_DONE"] && f.count > 1) {
        _done = YES;
        NSString *uuid = [f objectAtIndex:1];
        if (_fingerName.length)
            [SKTouchIDClient request:[NSString stringWithFormat:@"RENAME %@ %@", uuid, _fingerName] until:[NSArray arrayWithObject:@"RENAMED"] timeout:3];
        _print.complete = YES; _print.pulsing = NO; _hint.text = @"";
        [self showTitle:@"Complete" body:@"Touch ID is ready. Your fingerprint can now be used to unlock your iPhone."];
        _continue.hidden = NO;
        self.navigationItem.leftBarButtonItem = nil;
        self.navigationItem.hidesBackButton = YES;
    }
    else if ([k isEqualToString:@"ENROLL_FAIL"]) { [self failWith:@"Fingerprint enrollment didn't finish. Try again."]; }
}

// Overall fraction: the sensor's own progress; accepted scans (~12 per enrollment here) only until it reports one.
- (void)updateGlyph {
    CGFloat f = _progress > 0 ? _progress : _scans / 12.0;
    if (f > 0.97) f = 0.97;
    if (!_edges && f >= 0.5) {
        _edges = YES; _print.edgesPhase = YES;
        [self showTitle:@"Adjust Your Grip" body:@"Now place the edges of your fingertip on the Home button."];
    }
    _print.progress = _edges ? (f - 0.5) * 2 : f * 2;
}

- (void)failWith:(NSString *)msg {
    _done = YES;
    [self showTitle:@"Not Added" body:msg];
    _hint.text = @""; _print.pulsing = NO;
    [_continue setTitle:@"OK" forState:UIControlStateNormal];
    _continue.hidden = NO;
}

- (void)finish:(BOOL)ok {
    [_client close];
    void (^cb)(BOOL) = [[_onFinish copy] autorelease];
    [self dismissViewControllerAnimated:YES completion:^{ if (cb) cb(ok); }];
}
- (void)finishTapped { [self finish:_continue.hidden == NO && [_title.text isEqualToString:@"Complete"]]; }
- (void)cancelTapped { if (!_done) [_client send:@"CANCEL"]; [self finish:NO]; }

- (void)dealloc {
    [_client close]; [_client release];
    [_print release]; [_title release]; [_body release]; [_hint release]; [_continue release];
    [_fingerName release]; [_onFinish release];
    [super dealloc];
}
@end
