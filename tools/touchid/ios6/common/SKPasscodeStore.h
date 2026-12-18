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

// Skeuse software passcode: the real iOS 6 passcode needs a working SEP keybag, which Skeuse doesn't have yet.
// This passcode guards the Lock screen and Settings only (it does not encrypt data). Stored as a salted
// PBKDF2-SHA256 hash in /var/mobile/Library/SkeuseTouchID/passcode.plist (mode 0600, owner mobile).
#import <Foundation/Foundation.h>
#define SK_PASSCODE_CHANGED "com.skeuse.touchid.passcodechanged"
BOOL SKPasscodeIsSet(void);
BOOL SKPasscodeVerify(NSString *passcode);
BOOL SKPasscodeSet(NSString *passcode);   // nil or empty removes it
// MCProfileConnection unlockScreenType for the stored passcode: 0 simple (4 digits), 1 numeric, 2 alphanumeric;
// -1 when unset or unknown (stored before the type was recorded).
int SKPasscodeUnlockScreenType(void);
