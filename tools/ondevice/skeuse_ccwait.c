/*
 * Skeuse - iOS 6.1.4 on iPhone SE (1st gen, A9).
 * Copyright (C) 2026  KiwiOnGit
 * Co-authored (this file): Pavel Bibichenko
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 2 of the License, or
 * (at your option) any later version.
 */
#include <notify.h>
#include <unistd.h>
#include <stdint.h>
#include <string.h>

static int read_state(int token, uint64_t expected) {
    uint64_t state;
    return notify_get_state(token, &state) == NOTIFY_STATUS_OK && state == expected;
}

// Wait outside the modem job so launchd never advertises an idle server.
int main(int argc, char **argv) {
    int started, locked = 0;
    int unlock = argc == 2 && !strcmp(argv[1], "--unlocked");
    if (argc != 1 && !unlock) return 2;
    if (notify_register_check("com.apple.springboard.finishedstartup", &started)) return 1;
    if (unlock && notify_register_check("com.apple.springboard.lockstate", &locked)) {
        notify_cancel(started);
        return 1;
    }
    int ready = 0;
    for (unsigned i = 0; unlock || i < 120; i++) {
        ready = read_state(started, 1) && (!unlock || read_state(locked, 0));
        if (ready) break;
        sleep(1);
    }
    notify_cancel(started);
    if (unlock) notify_cancel(locked);
    return ready ? 0 : 1;
}
