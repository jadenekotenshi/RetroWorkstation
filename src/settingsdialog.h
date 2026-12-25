// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <QDialog>
class QCheckBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QTreeWidget;

class SettingsDialog : public QDialog {
    Q_OBJECT
public:
    explicit SettingsDialog(QWidget *parent = nullptr);
    void accept() override;
private:
    void look();
    QStringList folders() const;
    QLineEdit *m_library;
    QListWidget *m_folders;
    QTreeWidget *m_found;
    QLabel *m_note;
    QCheckBox *m_screen;
};
