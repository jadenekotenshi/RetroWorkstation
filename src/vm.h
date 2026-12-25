// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "options.h"
#include <QJsonObject>

struct Vm {
    QString dir;                          // its folder: vm.json, disks, NVRAM, log
    QString name, arch, summary, notes;
    QString family, templateId, unixzoo;
    QString emulator;                     // a binary of its own, else found by arch
    QString display;                      // lemu -display value; empty: lemu's default
    QString screen;                       // "app", "window" or empty: as in Settings
    // Whether RetroWorkstation shows the guest (lemu only). usually: the setting.
    bool inApp(bool usually) const;
    // Bridged networks changed to lemu's private one (NAT). False: there were none.
    bool useNat();
    QString engine;                       // empty: lemu; else see engine.h
    QString engineProgram;                // a copy of its own, else the one found
    Props settings;                       // what only that engine has
    OptionList options;
    OptionList cd;                        // how its lemu recipe attaches a CD drive

    bool load(const QString &dir, QString *error = nullptr);
    bool save(QString *error = nullptr) const;
    QString path(const QString &file) const;      // relative names are in dir
    // Files that must be there before it can start. dataDirs: lemu's own.
    QList<FileRef> missing(const QStringList &dataDirs = {}) const;
    QStringList arguments() const;
    QString machine() const { return Props(options.value("M")).type(); }
};

struct Template {
    QString id, name, vendor, family, arch, summary, notes, unixzoo;
    OptionList options, cd;
    QString engine;
    Props settings;
    Vm instantiate() const;
};
QList<Template> loadTemplates(QString *error = nullptr);

// Every folder in the library that has a vm.json.
QList<Vm> loadLibrary(const QString &root, QStringList *errors = nullptr);
QString freeFolder(const QString &root, const QString &name);
QString archLabel(const QString &arch);
