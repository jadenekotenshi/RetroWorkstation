// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "exchange.h"
#include <QDialog>
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;

class ExportDialog : public QDialog {
    Q_OBJECT
public:
    explicit ExportDialog(const Vm &vm, QWidget *parent = nullptr);
    void accept() override;               // asks where to
    bool exportTo(const QString &path);
    QCheckBox *disks, *media, *roms, *emulator;
    QString written;
private:
    Vm m_vm;
};

class ImportVmDialog : public QDialog {
    Q_OBJECT
public:
    explicit ImportVmDialog(const ImportPlan &plan, QWidget *parent = nullptr);
    void accept() override;
    struct Row {
        QComboBox *action;
        QLineEdit *text;                  // a file, or the size of a blank disk
        QPushButton *pick;
    };
    QList<Row> rows;                      // one for each of the plan's files
    QLineEdit *name;
    QCheckBox *emulator;
    QString made;                         // the new VM's folder
private:
    ImportPlan m_plan;
};
