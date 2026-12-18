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

#import "SKPreferences.h"
#import "SKEnrollController.h"
#import "../common/SKTouchIDClient.h"

static NSArray *SKFingers(BOOL *ok) {   // [{uuid, name}]
    NSArray *lines = [SKTouchIDClient request:@"LIST" until:[NSArray arrayWithObjects:@"END", @"ERR", nil] timeout:3];
    if (ok) *ok = lines != nil && [lines containsObject:@"END"];
    NSMutableArray *out = [NSMutableArray array];
    for (NSString *l in lines) {
        if (![l hasPrefix:@"ID "]) continue;
        NSArray *p = [[l substringFromIndex:3] componentsSeparatedByString:@"\t"];
        NSString *name = p.count > 1 && [[p objectAtIndex:1] length] ? [p objectAtIndex:1] : @"Fingerprint";
        [out addObject:[NSDictionary dictionaryWithObjectsAndKeys:[p objectAtIndex:0], @"uuid", name, @"name", nil]];
    }
    return out;
}

// ---------- one fingerprint: rename / delete ----------
@interface SKFingerDetailController : PSListController <UIActionSheetDelegate>
@end
@implementation SKFingerDetailController
- (NSString *)uuid { return [[self specifier] propertyForKey:@"uuid"]; }
- (id)specifiers {
    if (!_specifiers) {
        NSMutableArray *s = [NSMutableArray array];
        [s addObject:[PSSpecifier groupSpecifierWithName:nil]];
        PSSpecifier *name = [PSSpecifier preferenceSpecifierNamed:@"Name" target:self set:@selector(setName:specifier:)
                                                              get:@selector(nameForSpecifier:) detail:nil cell:PSEditTextCell edit:nil];
        [s addObject:name];
        [s addObject:[PSSpecifier groupSpecifierWithName:nil]];
        PSSpecifier *del = [PSSpecifier preferenceSpecifierNamed:@"Delete Fingerprint" target:self set:nil get:nil detail:nil cell:PSButtonCell edit:nil];
        del->action = @selector(deleteTapped:);
        [s addObject:del];
        _specifiers = [s retain];
        self.title = [[self specifier] name];
    }
    return _specifiers;
}
- (id)nameForSpecifier:(PSSpecifier *)s { return [[self specifier] name]; }
- (void)setName:(NSString *)n specifier:(PSSpecifier *)s {
    n = [n stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
    if (!n.length) return;
    [SKTouchIDClient request:[NSString stringWithFormat:@"RENAME %@ %@", [self uuid], n] until:[NSArray arrayWithObject:@"RENAMED"] timeout:3];
    [[self specifier] setName:n];
    self.title = n;
}
- (void)deleteTapped:(PSSpecifier *)s {
    UIActionSheet *a = [[[UIActionSheet alloc] initWithTitle:nil delegate:self cancelButtonTitle:@"Cancel"
                                      destructiveButtonTitle:@"Delete Fingerprint" otherButtonTitles:nil] autorelease];
    [a showInView:self.view];
}
- (void)actionSheet:(UIActionSheet *)a clickedButtonAtIndex:(NSInteger)i {
    if (i != a.destructiveButtonIndex) return;
    [SKTouchIDClient request:[NSString stringWithFormat:@"DELETE %@", [self uuid]] until:[NSArray arrayWithObject:@"DELETED"] timeout:3];
    [self.navigationController popViewControllerAnimated:YES];
}
@end

// ---------- Touch ID section (shared by the real Passcode Lock pane and the old standalone page) ----------
static NSString *SKNextName(void) {
    NSMutableSet *used = [NSMutableSet set];
    for (NSDictionary *f in SKFingers(NULL)) [used addObject:[f objectForKey:@"name"]];
    for (int i = 1; ; i++) { NSString *n = [NSString stringWithFormat:@"Finger %d", i]; if (![used containsObject:n]) return n; }
}
// The target must be a PSListController that responds to sk_addFinger: (see SKAddFinger).
NSArray *SKTouchIDSpecifiers(id target) {
    BOOL ok = NO;
    NSArray *fingers = SKFingers(&ok);
    NSMutableArray *s = [NSMutableArray array];

    PSSpecifier *g1 = [PSSpecifier groupSpecifierWithName:@"Use Touch ID For:"];
    [g1 setProperty:@"SK_TOUCHID_GROUP" forKey:@"id"];
    [s addObject:g1];
    PSSpecifier *unlock = [PSSpecifier preferenceSpecifierNamed:@"iPhone Unlock" target:target set:@selector(setPreferenceValue:specifier:)
                                                            get:@selector(readPreferenceValue:) detail:nil cell:PSSwitchCell edit:nil];
    [unlock setProperty:@"com.skeuse.touchid" forKey:@"defaults"];
    [unlock setProperty:@"unlockEnabled" forKey:@"key"];
    [unlock setProperty:[NSNumber numberWithBool:YES] forKey:@"default"];
    [unlock setProperty:@"com.skeuse.touchid.prefschanged" forKey:@"PostNotification"];
    [s addObject:unlock];

    PSSpecifier *g2 = [PSSpecifier groupSpecifierWithName:@"Fingerprints"];
    [g2 setProperty:(ok ? @"Rest a finger on the Home button while the Lock screen is showing to unlock your iPhone. After a restart, your passcode is required once before Touch ID can unlock it. On Skeuse the passcode protects the Lock screen and Settings; it does not encrypt your data."
                        : @"Touch ID isn't available right now: the Touch ID service on this iPhone isn't responding.")
             forKey:@"footerText"];
    [s addObject:g2];
    for (NSDictionary *f in fingers) {
        PSSpecifier *row = [PSSpecifier preferenceSpecifierNamed:[f objectForKey:@"name"] target:target set:nil get:nil
                                                          detail:[SKFingerDetailController class] cell:PSLinkCell edit:nil];
        [row setProperty:[f objectForKey:@"uuid"] forKey:@"uuid"];
        [s addObject:row];
    }
    if (ok && fingers.count < 5) {
        PSSpecifier *add = [PSSpecifier preferenceSpecifierNamed:@"Add a Fingerprint…" target:target set:nil get:nil detail:nil cell:PSButtonCell edit:nil];
        add->action = @selector(sk_addFinger:);
        [s addObject:add];
    }
    return s;
}
void SKAddFinger(PSListController *host) {
    SKEnrollController *e = [[[SKEnrollController alloc] init] autorelease];
    e.fingerName = SKNextName();
    __block PSListController *me = host;
    e.onFinish = ^(BOOL enrolled) { [me reloadSpecifiers]; };
    UINavigationController *nav = [[[UINavigationController alloc] initWithRootViewController:e] autorelease];
    [host presentViewController:nav animated:YES completion:nil];
}

// ---------- standalone page (kept for compatibility; Settings now opens the real Passcode Lock pane) ----------
@interface SKTouchIDListController : PSListController
@end
@implementation SKTouchIDListController
- (id)specifiers {
    if (!_specifiers) _specifiers = [SKTouchIDSpecifiers(self) retain];
    return _specifiers;
}
- (void)viewWillAppear:(BOOL)animated { [super viewWillAppear:animated]; [self reloadSpecifiers]; }
- (void)sk_addFinger:(PSSpecifier *)s { SKAddFinger(self); }
@end
