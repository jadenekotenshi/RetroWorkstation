// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <QDialog>
class QLabel;
class QPushButton;
class QTreeWidget;

class ImportDialog : public QDialog {
    Q_OBJECT
public:
    explicit ImportDialog(QWidget *parent = nullptr);
    void add(const QStringList &scripts);
    void run();
    QStringList made;                     // folders of the new VMs
private:
    void update();
    QTreeWidget *m_list;
    QLabel *m_note;
    QPushButton *m_go;
};
