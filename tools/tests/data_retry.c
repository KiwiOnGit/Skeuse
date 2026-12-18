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

#include <assert.h>
#include "data_retry.h"

int main(void) {
    DataRetry retry = {0};
    const unsigned delays[] = {5, 10, 20, 40, 60, 60, 60};
    const double due[] = {0, 5, 15, 35, 75, 135, 195};
    for (unsigned i = 0; i < sizeof(due) / sizeof(*due); ++i) {
        assert(shouldActivate(&retry, 0, due[i]));
        assert(retry.delay == delays[i]);
        assert(!shouldActivate(&retry, 0, due[i]));
        assert(!shouldActivate(&retry, 0, due[i] + 4.99));
        if (i > 0) assert(!shouldActivate(&retry, 0, due[i] + retry.delay - 0.01));
    }
    assert(!shouldActivate(&retry, 1, 201));
    assert(shouldActivate(&retry, 0, 202));
    assert(retry.delay == 5);
    assert(shouldActivate(&retry, 0, 100)); // clock adjusted backwards
}
