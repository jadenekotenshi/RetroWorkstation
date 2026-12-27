// SPDX-License-Identifier: GPL-2.0-or-later
// lemu's command line as data. A VM is an ordered list of options, so
// anything lemu understands survives editing, known to RetroWorkstation or not.
#pragma once
#include <QJsonArray>
#include <QList>
#include <QString>
#include <QStringList>

// The value of one option: "scsi-hd,drive=hd0,scsi-id=0". ",," is a comma.
class Props {
public:
    struct Item { QString key, value; bool bare = false; };
    Props() = default;
    explicit Props(const QString &text);
    QString toString() const;
    bool has(const QString &key) const;
    QString get(const QString &key, const QString &def = {}) const;
    void set(const QString &key, const QString &value);   // keeps its place
    void remove(const QString &key);
    QString type() const;                 // the leading bare word: device, machine...
    void setType(const QString &type);
    QList<Item> items;
};

struct Option {
    QString name;                         // without the dash
    QString value;
    bool hasValue = true;
    bool operator==(const Option &o) const
    { return name == o.name && value == o.value && hasValue == o.hasValue; }
};

// A file a VM needs, and where in the options it is named.
struct FileRef {
    enum Role { Disk, Cdrom, Floppy, Nvram, Firmware, Folder, Kernel };
    int option = -1;
    QString key;                          // empty: the whole value
    QString path;
    Role role = Disk;
    bool required = true;                 // false: lemu makes it if missing
    int blankSize = 0;                    // > 0: a zeroed file of this size works
};
QString roleName(FileRef::Role role);

struct DriveInfo {
    int drive = -1;                       // index of -drive / -hda...
    int device = -1;                      // index of the -device using it
    QString id, file, format, place;
    FileRef::Role role = FileRef::Disk;
    bool scsi = false;
};

struct NetInfo {
    int backend = -1;                     // -nic or -netdev
    int device = -1;                      // -device, or -net nic
    QString type, model, mac, id;
    bool nic = false;                     // one -nic holds both halves
};

class OptionList : public QList<Option> {
public:
    using QList<Option>::QList;
    static OptionList fromJson(const QJsonArray &a);
    QJsonArray toJson() const;
    int find(const QString &name, int from = 0) const;
    QString value(const QString &name) const;
    void setValue(const QString &name, const QString &value);   // empty removes
    QStringList arguments() const;

    QList<FileRef> files(const QString &arch = {}) const;
    void setFile(const FileRef &ref, const QString &path);
    // The arch tells what a -drive without if= is on this machine.
    QList<DriveInfo> drives(const QString &arch = {}) const;
    QList<NetInfo> nics() const;

    // New drives copy the way an existing one is attached, which is how a
    // machine's controller, drive model and block size stay right.
    int addDisk(const QString &file, const QString &format);
    bool nextDiskIsScsi(const QString &arch) const;     // the one addDisk would add
    int addCdrom(const QString &file, const OptionList &recipe);
    int addFloppy(const QString &file, const QString &format);
    void removeDrive(const DriveInfo &d);
    void setDriveFile(const DriveInfo &d, const QString &file, const QString &format);

private:
    QString newId(const QString &stem) const;
    int freeScsiId(bool fromTop) const;
};

// {now-28y}, {utcnow-28y}: clocks set back for guests that stop at 2000.
QString expandClock(const QString &value);
// qcow2, vmdk... from the file's first bytes; "raw" for plain images;
// empty when lemu should work it out.
QString detectFormat(const QString &path);
QString shellQuote(const QString &arg);
