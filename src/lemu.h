// SPDX-License-Identifier: GPL-2.0-or-later
// Finds lemu binaries and asks them what they can emulate. RetroWorkstation has no
// machine or device tables of its own.
#pragma once
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QProcessEnvironment>
#include <QSharedPointer>
#include <QStringList>

struct Machine { QString name, alias, description; int maxCpus = 1; bool isDefault = false; };
struct Device { QString name, bus, description, category; };
struct Property { QString name, type, description, def; QStringList choices = {}; };

class Lemu {
public:
    // Asks the binary once; later calls for the same file are answered from memory.
    static QSharedPointer<Lemu> probe(const QString &binary, QString *error = nullptr);

    QString binary, version;
    bool isLemu = false;                  // not stock QEMU
    QList<Machine> machines;
    QList<Device> devices;
    QStringList cpus, displays, vgas, dataDirs;
    QStringList netdevs;                  // empty: it did not say
    QStringList launchArgs;               // -L for firmware kept beside the binary

    const Machine *machine(const QString &name) const;    // by name or alias
    // Options not every machine has or uses, eg hpux-idle on the B160L.
    QList<Property> machineProperties(const QString &machine);
    QList<Property> deviceProperties(const QString &device);

private:
    QHash<QString, QList<Property>> cache;
};

// One short-lived lemu with no machine; returns each command's answer.
QList<QJsonObject> askQmp(const QString &binary, const QList<QJsonObject> &commands, QString *error = nullptr);

// What this binary can run a guest with on the computer's own processor: kvm,
// hvf, whpx, nvmm. Usually none; the guest must have the same kind of processor.
QStringList directAccels(const QString &binary);

QString thisPlatform();                    // eg macos-arm64, as the lemu kits name it
// For running a program that may come from an exported VM: then the libraries
// it needs are in this folder, near it.
inline const QString libraryFolder = "rw-lib";
QProcessEnvironment emulatorEnvironment(const QString &binary);

class Emulators {
public:
    explicit Emulators(const QStringList &folders = {}) : folders(folders) {}
    // qemu-system-<arch> in the folders, then in the folders below them, then PATH.
    // With a machine, the first one that has it, or else the first.
    QString find(const QString &arch, const QString &machine = {}) const;
    // The one to run a PC directly with, by this accelerator or, if empty, any.
    // For i386 that may be qemu-system-x86_64: often only that is built with one.
    QString findDirect(const QString &arch, const QString &machine, const QString &accel = {}) const;
    bool has(const QString &arch, const QString &machine) const;
    QString tool(const QString &name, const QString &nextTo = {}) const;      // qemu-img
    QStringList arches() const;
    QString vgaBios() const;            // the free one lemu comes with
    QStringList folders;
private:
    QStringList all(const QString &name) const;
    QStringList everywhere() const;
};
