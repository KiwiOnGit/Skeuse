// SPDX-License-Identifier: GPL-2.0-or-later

/* Built into the 6s display tweak. Only Preferences gets the button action.
 * Minimal declarations for the armv7s build without an iOS SDK. */
#include <spawn.h>
#include <sys/wait.h>
#include <string.h>
#include <stdlib.h>

extern Class objc_getClass(const char *);
extern signed char class_addMethod(Class, SEL, id (*)(id, SEL, ...), const char *);
extern unsigned char CFPreferencesAppSynchronize(id);

@interface NSObject
+ (id)alloc;
- (void)release;
@end
@interface UIAlertView : NSObject
- (id)initWithTitle:(id)title message:(id)message delegate:(id)delegate
  cancelButtonTitle:(id)cancel otherButtonTitles:(id)other, ...;
- (void)show;
@end

@interface SkeuseDisplayAlert : NSObject
+ (void)alertView:(id)alert clickedButtonAtIndex:(int)index;
@end

static void confirm_respring(id self, SEL cmd, id specifier) {
    UIAlertView *alert = [[UIAlertView alloc] initWithTitle:@"Respring?"
        message:@"This restarts the Home screen and may close open apps. Save your work first."
        delegate:objc_getClass("SkeuseDisplayAlert") cancelButtonTitle:@"Cancel"
        otherButtonTitles:@"Respring", (id)0];
    [alert show];
    [alert release];
}

@implementation SkeuseDisplayAlert
+ (void)load {
    if (strcmp(getprogname(), "Preferences")) return;
    /* The Skeuse subclass may be registered after this tweak loads. */
    Class controller = objc_getClass("PSListController");
    if (controller)
        class_addMethod(controller, @selector(skeuseConfirmRespring:),
                        (id (*)(id, SEL, ...))confirm_respring, "v@:@");
}

+ (void)alertView:(id)alert clickedButtonAtIndex:(int)index {
    if (index != 1) return;
    CFPreferencesAppSynchronize(@"com.skeuse.enhancements");
    char *args[] = { "killall", "-TERM", "SpringBoard", NULL };
    char *env[] = { NULL };
    pid_t pid;
    int status;
    if (posix_spawn(&pid, "/usr/bin/killall", NULL, NULL, args, env) == 0 &&
        waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0)
        return;
    UIAlertView *error = [[UIAlertView alloc] initWithTitle:@"Couldn’t Respring"
        message:@"Quit and reopen each app to apply the display setting."
        delegate:(id)0 cancelButtonTitle:@"OK" otherButtonTitles:(id)0];
    [error show];
    [error release];
}
@end
