// SPDX-License-Identifier: GPL-2.0-or-later
// A VM as one .tar.zst file: a folder with vm.json, the files it needs under
// relative names, retroworkstation-export.json which lists them all, also those
// left out, and if wanted the emulator. Unpacked by hand into the library it works too.
#pragma once
#include "archive.h"
#include "lemu.h"
#include "vm.h"

struct ExchangeFile {
    FileRef::Role role = FileRef::Disk;
    QString name;                         // in the VM's folder
    QString source;                       // where it is now; empty: nowhere
    QString format;                       // of a disk
    qint64 size = 0;                      // of the file
    qint64 capacity = 0;                  // of a disk, as the guest sees it; 0: not known
    bool included = false;
    bool flatten = false;                 // needs other files: copied into one with qemu-img
};

struct ExportOptions { bool disks = true, media = false, roms = true, emulator = false; };

struct ExportPlan {
    Vm vm;                                // as it is written
    QString folder;
    QList<ExchangeFile> files;
    struct Extra { QString name, source, link; bool executable; };
    QList<Extra> emulator;
    QString label, program, qemuImg;
    qint64 bytes = 0;                     // before compression
};
bool planExport(const Vm &vm, const ExportOptions &what, const Emulators &emus, ExportPlan *plan, QString *error);
// Replaces path only when it is whole. Slow: not for the interface's thread.
bool writeExport(const ExportPlan &plan, const QString &path, Progress *progress, QString *error);

struct ImportPlan {
    enum Action { Keep, Blank, Use, Leave };    // Leave: an empty drive, or a file to add later
    struct File : ExchangeFile { Action action = Keep; QString use; qint64 blank = 0; };
    QString path;
    Vm vm;
    QList<File> files;
    QString label, platform;              // of the emulator in it; empty: none
    bool canUseEmulator = false;          // it is for this kind of computer
    bool useEmulator = false;
    QString qemuImg;
    qint64 bytes() const;                 // that Keep will take, at most
};
bool readExport(const QString &path, ImportPlan *plan, QString *error);
// Makes the VM in a new folder of the library; nothing is left there if it fails.
bool importExport(const ImportPlan &plan, const QString &library, Progress *progress, QString *folder, QString *error);

qint64 diskCapacity(const QString &path);       // 0: not known
bool needsOtherFiles(const QString &path);      // a qcow2 on top of another image
// Empty on success. bytes: the disk's size.
QString createImage(const QString &qemuImg, const QString &path, const QString &format, qint64 bytes);
