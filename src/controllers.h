// SPDX-License-Identifier: GPL-2.0-or-later
// Where new drives go on a PC: its IDE channels or a SCSI card. For Edit and for the wizard.
#pragma once
#include "lemu.h"
#include "options.h"
#include <QDialog>
#include <functional>
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;

class AddControllerDialog : public QDialog {
    Q_OBJECT
public:
    // Only the cards this lemu has and the machine has slots for.
    static QList<ScsiCard> choices(const Lemu &l, const OptionList &o);
    AddControllerDialog(const QList<ScsiCard> &cards, QWidget *parent);
    QString type() const;
    QString rom() const;                        // empty: none
    QComboBox *card;
    QLineEdit *romFile;
private:
    QLabel *m_about;
    QWidget *m_romBox;
};

class ControllerBox : public QWidget {
    Q_OBJECT
public:
    explicit ControllerBox(OptionList *options, QWidget *parent = nullptr);
    // Hides itself for machines without IDE, and when another emulator runs the VM.
    void setVm(const QSharedPointer<Lemu> &l, const QString &arch, bool lemuRunsIt);
    void fill(const QString &select = {});
    // Its name in lists: with the id where there are several.
    static QString label(const ScsiCard &c, const QList<ScsiCard> &all);
    QString current() const;                    // for OptionList::addDisk and addCdrom
    // Cards before this place in the options cannot be removed here.
    int keep = 0;
    std::function<bool(const QString &)> alsoUsed;      // by drives not in the options yet
    std::function<QString(const QString &)> nameRom = [](const QString &p) { return p; };
signals:
    void changed();
private:
    void add();
    void remove();
    OptionList *m_o;
    QSharedPointer<Lemu> m_lemu;
    QString m_arch;
    QComboBox *m_list;
    QPushButton *m_remove;
};
