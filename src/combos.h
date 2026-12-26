// SPDX-License-Identifier: GPL-2.0-or-later
// Key combinations that are hard to press on this computer's keyboard.
#pragma once
#include "vm.h"

struct Combo { QString label; QStringList keys; QString group; };   // QEMU's key names; group: a submenu
QList<Combo> combos(const Vm &vm);
// "Ctrl + Alt+F2" to key names. Empty: nothing in it.
QStringList parseKeys(const QString &text);
