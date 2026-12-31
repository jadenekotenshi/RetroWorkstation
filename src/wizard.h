// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "lemu.h"
#include "vm.h"
#include <QWizard>
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class NetworkBox;
class QTreeWidget;
class QTreeWidgetItem;

class NewVmWizard : public QWizard {
    Q_OBJECT
public:
    explicit NewVmWizard(QWidget *parent = nullptr);
    void accept() override;               // makes the folder and its files
    Vm vm;
    Emulators emus;
    QSharedPointer<Lemu> lemu() const { return Lemu::probe(emus.find(vm.arch, vm.machine())); }
};

class GuestPage : public QWizardPage {
    Q_OBJECT
public:
    explicit GuestPage(NewVmWizard *w);
    bool isComplete() const override;
    bool validatePage() override;
    bool choose(const QString &id);       // a template id, or "empty/<arch>"
private:
    void filter(const QString &text);
    void showCurrent();
    NewVmWizard *w;
    QList<Template> m_all;
    QLineEdit *m_search;
    QTreeWidget *m_tree;
    QLabel *m_about;
};

class BasicsPage : public QWizardPage {
    Q_OBJECT
public:
    explicit BasicsPage(NewVmWizard *w);
    void initializePage() override;
    bool isComplete() const override;
    bool validatePage() override;
    QString installCd() const;
private:
    void fillMachine();
    void changeMachine();
    NewVmWizard *w;
    QLineEdit *m_name, *m_memory, *m_cd;
    QComboBox *m_machine, *m_engine;
    QLabel *m_where, *m_warning;
};

class NetworkPage : public QWizardPage {
    Q_OBJECT
public:
    explicit NetworkPage(NewVmWizard *w);
    void initializePage() override;
    NetworkBox *box;
private:
    NewVmWizard *w;
};

class ControllerBox;
class ScsiSize;

class FilesPage : public QWizardPage {
    Q_OBJECT
public:
    enum Action { Create, Use, Blank, Lemus, Empty, Later };
    struct Row {
        FileRef ref;
        QComboBox *action;
        QLineEdit *path;                    // a file, or the size of a new disk
        ScsiSize *size;                     // null: not a SCSI disk
        double gigabytes() const;
    };
    explicit FilesPage(NewVmWizard *w);
    void initializePage() override;
    void cleanupPage() override;
    void lookIn(const QString &folder);
    // Disks the system's settings do not have. Made or attached at the end.
    struct Extra {
        QString file, format;
        double gb = 0;                      // 0: a file that is there already
        QString on = {};                    // its controller, as OptionList::addDisk wants it
    };
    QString add(const Extra &d);            // empty, or why not
    bool attach(OptionList *o, const QList<Extra> &disks) const;
    QList<Extra> extras;
    bool taken(const QString &name) const;  // by another of its files
    QList<Row> rows;
    QCheckBox *copyDisks;
    ControllerBox *controllers;
    int base = 0;                           // options from here on are controllers added here
private:
    NewVmWizard *w;
    QWidget *m_box;
    QLabel *m_found;
    QListWidget *m_extras;
    void showExtras();
    OptionList withExtras() const;
};
