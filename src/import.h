// SPDX-License-Identifier: GPL-2.0-or-later
// Makes a VM from a shell script that starts lemu or QEMU.
#pragma once
#include "vm.h"

struct ScriptImport {
    Vm vm;                                // dir is empty: the caller picks it
    QStringList remarks;                  // for the person importing
};

// The script really runs, so its variables and choices come out right, but in
// a scratch folder of links to its own folder's files, with stand-ins for
// lemu, qemu-img and sudo that only write down what they are given.
// "with": what to run it with, eg "NET=user -cd".
bool importScript(const QString &script, const QString &with, ScriptImport *out, QString *error);

// Scripts that start lemu in a folder and the folders in it, each file once.
QStringList findScripts(const QString &folder);
