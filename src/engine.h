// SPDX-License-Identifier: GPL-2.0-or-later
// Other emulators a VM can run in: IRIS (SGI), es40 (Alpha) and Previous
// (NeXT). A VM is still described by lemu's options; these read its disks,
// memory and network from them, and write the emulator's own config file at
// each start. What only that emulator has is in Vm::settings.
#pragma once
#include "lemu.h"
#include "vm.h"
#include <QMap>

// How to start a VM, whichever program it is.
struct Launch {
    QString program, label;
    QStringList args;
    QMap<QString, QString> environment;
    bool qmpSocket = false;               // lemu: Runner adds -qmp
    bool screen = false;                  // lemu: no window, Runner adds -vnc
    int qmpPort = 0;                      // es40
    QString vgaBios;                      // es40: Emulators::vgaBios(), for want of an S3 one
    OptionList options;                   // the VM's, for Runner to note down
};

namespace Engine {
// "" is lemu. Those that can run this VM, lemu first.
QStringList choices(const Vm &vm);
// The one to suggest for a new VM: IRIS or es40 when found here, as lemu's
// SGI and Alpha machines are less complete.
QString suggested(const Vm &vm, const Emulators &emus);
QString label(const QString &engine);
QString home(const QString &engine);      // its web page
QString find(const QString &engine, const Emulators &emus);
QString program(const Vm &vm, const Emulators &emus);
QString version(const QString &engine, const QString &program);

QString machineName(const Vm &vm);        // for people
QList<Property> settings(const Vm &vm);
QString about(const Vm &vm);              // what carries over from lemu's settings and what does not
bool uses(const Vm &vm, const FileRef &file);         // needs it to start
bool replaceable(const Vm &vm, const FileRef &file);  // but does without: an ES40's S3 BIOS
bool readsQcow2(const QString &engine);
QList<DriveInfo> toConvert(const Vm &vm); // disks in a format it cannot read

// Writes the config file. Nothing else in the VM's folder is touched.
bool prepare(const Vm &vm, const QString &program, Launch *out, QString *error);
// The config file's text; ports are for its control and monitor sockets.
QByteArray config(const Vm &vm, int port, const QByteArray &previousFile = {});
QString configFile(const Vm &vm);
}
