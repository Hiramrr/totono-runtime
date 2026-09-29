#import <AppKit/AppKit.h>
#include <cstdio>

// Win32 MessageBox button ids, matching the Mware script constants.
static int runAlert(const char *title, const char *body, unsigned type) {
    NSAlert *alert = [[NSAlert alloc] init];
    alert.messageText = [NSString stringWithUTF8String:title] ?: @"";
    alert.informativeText = [NSString stringWithUTF8String:body] ?: @"";
    struct Button { const char *label; int id; };
    Button buttons[3]; int count = 0;
    switch (type & 0xF) {
        case 1: buttons[0] = {"OK", 1}; buttons[1] = {"Cancel", 2}; count = 2; break;
        case 2: buttons[0] = {"Abort", 3}; buttons[1] = {"Retry", 4}; buttons[2] = {"Ignore", 5}; count = 3; break;
        case 3: buttons[0] = {"Yes", 6}; buttons[1] = {"No", 7}; buttons[2] = {"Cancel", 2}; count = 3; break;
        case 4: buttons[0] = {"Yes", 6}; buttons[1] = {"No", 7}; count = 2; break;
        case 5: buttons[0] = {"Retry", 4}; buttons[1] = {"Cancel", 2}; count = 2; break;
        default: buttons[0] = {"OK", 1}; count = 1; break;
    }
    for (int i = 0; i < count; ++i) [alert addButtonWithTitle:[NSString stringWithUTF8String:buttons[i].label]];
    switch (type & 0xF0) {
        case 0x10: alert.alertStyle = NSAlertStyleCritical; break;
        case 0x30: alert.alertStyle = NSAlertStyleWarning; break;
        default: alert.alertStyle = NSAlertStyleInformational; break;
    }
    NSModalResponse response = [alert runModal];
    if (response == NSAlertSecondButtonReturn && count >= 2) return buttons[1].id;
    if (response == NSAlertThirdButtonReturn && count >= 3) return buttons[2].id;
    return buttons[0].id;
}

int tn_show_message_box(const char *title, const char *body, unsigned type) {
    // ponytail: faceless hosts (tests, CLI) log and take IDOK; only the app shows modally.
    if ([NSRunningApplication currentApplication].activationPolicy != NSApplicationActivationPolicyRegular) {
        std::fprintf(stderr, "%s\n%s\n", title, body);
        return 1;
    }
    if ([NSThread isMainThread]) return runAlert(title, body, type);
    __block int result = 1;
    dispatch_sync(dispatch_get_main_queue(), ^{ result = runAlert(title, body, type); });
    return result;
}
