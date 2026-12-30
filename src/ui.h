// SPDX-License-Identifier: GPL-2.0-or-later
// Pieces the windows share.
#pragma once
#include "exchange.h"
#include "lemu.h"
#include "options.h"
#include <QComboBox>
#include <QDialog>
#include <QIcon>
#include <QTableWidget>
#include <functional>

class QComboBox;
class QHBoxLayout;
class QLineEdit;
class QPushButton;
class QSpinBox;

struct Settings {
    static QString library();
    static void setLibrary(const QString &path);
    static Emulators emulators();
    static void setFolders(const QStringList &folders);
    static QString pictures();                  // where screenshots go
    static QString screenPlace();               // as Vm::place
    static void setScreenPlace(const QString &place);
};

QHBoxLayout *buttons(std::initializer_list<QPushButton *> l);       // side by side at the left
QIcon archIcon(const QString &arch);
QString fileFilter(FileRef::Role role);
// Last folder used, remembered per kind of file.
QString pickFile(QWidget *parent, FileRef::Role role, const QString &start = {});
// Runs work off the interface thread behind a "please wait" box.
bool runBusy(QWidget *parent, const QString &text, const std::function<QString()> &work);
// The same with a bar and Cancel, which asks nothing and tells nothing.
bool runLong(QWidget *parent, const QString &text, const std::function<bool(Progress *, QString *)> &work);
// Makes raw copies of the disks the VM's emulator cannot read and uses those;
// the originals stay. Asks first. False: not done.
bool convertDisks(QWidget *parent, struct Vm &vm, const Emulators &emus);
void fillMachines(QComboBox *box, const Lemu *lemu, const QString &current);
QString machineIn(const QComboBox *box);

// The usual sizes of SCSI disks, 1 to 300 GB, or one typed beside it.
class ScsiSize : public QComboBox {
    Q_OBJECT
public:
    explicit ScsiSize(double start, QWidget *parent = nullptr);     // at the first size from `start` up
    bool isCustom() const { return currentData().toDouble() <= 0; }
    double gigabytes(const QString &custom) const;
};
double gigabytesIn(const QString &text);                     // 0: not a size
inline qint64 diskBytes(double gigabytes) { return qint64(gigabytes * 1024) << 20; }

class NewDiskDialog : public QDialog {
    Q_OBJECT
public:
    NewDiskDialog(const QString &name, bool scsi, QWidget *parent);
    QString fileName() const;
    QString format() const;
    double gigabytes() const;
private:
    QLineEdit *m_name;
    ScsiSize *m_scsi = nullptr;
    QComboBox *m_size, *m_format;
};

// Name, value and meaning of every property lemu reports for a thing.
class PropertyTable : public QTableWidget {
    Q_OBJECT
public:
    explicit PropertyTable(QWidget *parent = nullptr);
    void show(const QList<Property> &known, const Props &now);
    void setReadOnly() { m_readOnly = true; }               // from the next show
signals:
    void edited(const QString &key, const QString &value);     // empty: back to the default
private:
    bool m_readOnly = false, m_fitting = false, m_moved = false;
};
