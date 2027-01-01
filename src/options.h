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

// What -smp says: how many CPUs, and how they are spread over sockets.
struct CpuLayout {
    explicit CpuLayout(const QString &smp);
    int count = 0;                        // 0: the machine's default
    bool given = false;                   // sockets, cores or threads are named
    int sockets = 1, cores = 1, threads = 1;
    int others = 1;                       // dies, clusters and such, multiplied
    int total() const { return sockets * cores * threads * others; }
    QString text() const;                 // for people
    static QString withCount(const QString &smp, int count);
    static QString with(const QString &smp, int sockets, int cores, int threads);
    static QString without(const QString &smp);     // only the number is left to lemu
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
    // Where it is on its controller. Without a position in the options this is
    // the one lemu will give it, and fixed is false.
    enum Bus { Other, Ide, Scsi } bus = Other;
    QString group;                        // the controller; empty: the machine's own
    int channel = 0, unit = -1;           // unit: SCSI ID, or 0 and 1 on an IDE channel
    bool fixed = false;
};

// A place a drive can be moved to.
struct Position {
    int channel = 0, unit = 0;
    QString place;                        // "SCSI 3", "IDE 1:0"
    int taken = -1;                       // the other drive there, as DriveInfo::drive
    bool current = false;
};

struct NetInfo {
    int backend = -1;                     // -nic or -netdev
    int device = -1;                      // -device, or -net nic
    QString type, model, mac, id;
    bool nic = false;                     // one -nic holds both halves
};

// A SCSI controller given with -device.
struct ScsiCard {
    int option = -1;
    QString type, bus;                    // "scsi0.0", as bus= wants it
    QString name, about;
    QString group() const { return bus == "scsi.0" ? QString() : bus; }   // as in DriveInfo
    static const QList<ScsiCard> &known();                  // those for PCs
    static ScsiCard find(const QString &type);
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
    // The accelerator that runs the guest on the computer's own processor, or
    // empty when it is emulated. With one, emulation stays as the second choice,
    // which lemu takes where the first is missing.
    QString direct() const;
    void setDirect(const QString &accel);
    static QStringList directAccels() { return {"kvm", "hvf", "whpx", "nvmm"}; }

    QList<FileRef> files(const QString &arch = {}) const;
    QByteArray newNvram(int size) const;            // what a new NVRAM file starts with
    void setFile(const FileRef &ref, const QString &path);
    // The arch tells what a -drive without if= is on this machine.
    QList<DriveInfo> drives(const QString &arch = {}) const;
    QList<NetInfo> nics() const;

    // New drives copy the way an existing one is attached, which is how a
    // machine's controller, drive model and block size stay right.
    // `on` chooses the controller: `ide`, or the bus of a ScsiCard.
    static inline const QString ide = "ide";
    int addDisk(const QString &file, const QString &format, const QString &arch = {}, const QString &on = {});
    bool nextDiskIsScsi(const QString &arch, const QString &on = {}) const;     // the one addDisk would add
    int addCdrom(const QString &file, const OptionList &recipe, const QString &arch = {}, const QString &on = {});
    QList<ScsiCard> scsiCards() const;
    QString addScsiCard(const QString &type, const QString &rom = {});          // its bus
    bool usesBus(const ScsiCard &card, const QString &arch) const;              // by any device
    bool hasIde(const QString &arch) const;                                     // of the machine's own
    int addFloppy(const QString &file, const QString &format);
    void removeDrive(const DriveInfo &d);
    // Empty for drives without an IDE position or SCSI ID.
    QList<Position> positions(const DriveInfo &d, const QString &arch, const QString &engine = {}) const;
    // A drive already there takes the place of d. All others stay where they are.
    void setPosition(const DriveInfo &d, const Position &to, const QString &arch);
    // Moves d to another controller, given as in addDisk: to the same SCSI ID if
    // that is free there. Its new DriveInfo::drive, or -1 if there is no place.
    int setController(const DriveInfo &d, const QString &on, const QString &arch);
    void setDriveFile(const DriveInfo &d, const QString &file, const QString &format);

private:
    QString newId(const QString &stem) const;
    int freeScsiId(bool fromTop, const QString &arch, const QString &on = {}) const;   // without `on`, free everywhere
    QString scsiGroup(const QString &bus, const QString &arch) const;
    QPair<int, int> ideShape(const QString &group) const;   // channels, drives on each
    QString controller(const QString &group) const;         // its -device type
    void writePosition(int drive, int device, DriveInfo::Bus bus, int channel, int unit);
};

// {now-28y}, {utcnow-28y}: clocks set back for guests that stop at 2000.
QString expandClock(const QString &value);
// qcow2, vmdk... from the file's first bytes; "raw" for plain images;
// empty when lemu should work it out.
QString detectFormat(const QString &path);
QString shellQuote(const QString &arg);
