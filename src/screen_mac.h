// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <functional>
// Everything typed goes to key(), before macOS takes it for menu shortcuts. With
// a move(), the pointer also stands still and only its movement is reported.
// key(code, character, down) has macOS's key numbers.
void *macCapture(std::function<void(int, unsigned, bool)> key, std::function<void(int, int)> move);
void macRelease(void *capture);
