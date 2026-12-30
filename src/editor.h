// SPDX-License-Identifier: GPL-2.0-or-later
// Every page edits the same option list and reads it again when shown.
#pragma once
#include "lemu.h"
#include "ui.h"
#include "vm.h"
#include <QDialog>
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QSpinBox;
class QStackedWidget;
class QTableWidget;
class QTreeWidget;

struct Forward { QString proto, hostAddr, hostPort, guestAddr, guestPort; };
bool parseForward(const QString &text, Forward *f);
QString forwardText(const Forward &f);

class Editor : public QDialog {
    Q_OBJECT
public:
    enum Mode { Change, View };                 // View: nothing can be changed or saved
    explicit Editor(const Vm &vm, QWidget *parent = nullptr, Mode mode = Change);
    bool viewOnly() const { return m_viewOnly; }
    void showCommand(const QString &command);   // the one it was started with, not one made up here
    void showDiscs(const QString &text);        // what is in the drives now
    Vm vm;
    void showPage(int n);
    void accept() override;

private:
    QWidget *generalPage();
    QWidget *enginePage();
    void fillEngine();
    QWidget *machinePage();
    QWidget *storagePage();
    QWidget *networkPage();
    QWidget *devicePage();
    QWidget *optionsPage();
    QWidget *notesPage();
    void refresh();
    void lock();
    void findLemu();
    void changeMachine();
    void fillStorage();
    void fillNetwork(int select = 0);
    void showNic();
    void setBackend(const QString &type);
    void setCard(const QString &key, const QString &value);
    void saveForwards();
    void fillDevices(int select = -1);
    void showDevice();
    void addDevice();
    void fillOptions(int select = -1);
    void preview();
    DriveInfo currentDrive() const;
    NetInfo currentNic() const;

    const bool m_viewOnly;
    QString m_command;
    QLabel *m_discs;
    Emulators m_emus;
    QSharedPointer<Lemu> m_lemu;
    bool m_loading = false;
    QListWidget *m_list;
    QStackedWidget *m_pages;
    // general
    QLineEdit *m_name, *m_emulator, *m_memory, *m_screen, *m_boot, *m_clock;
    QComboBox *m_machine, *m_cpu, *m_vga, *m_display, *m_place;
    QSpinBox *m_smp;
    QLabel *m_lemuNote;
    // emulator
    QComboBox *m_engine;
    QLineEdit *m_engineProgram;
    QLabel *m_engineNote;
    PropertyTable *m_engineProps;
    QWidget *m_engineBox;
    // machine options
    PropertyTable *m_machineProps;
    QLabel *m_machineNote;
    // storage
    QTreeWidget *m_drives;
    QComboBox *m_position;
    void fillPositions();
    // network
    QListWidget *m_nics;
    QWidget *m_nicBox;
    QComboBox *m_backend, *m_model;
    QLineEdit *m_ifname, *m_mac;
    QLabel *m_ifLabel;
    QWidget *m_forwardBox;
    QTableWidget *m_forwards;
    QHash<QString, QString> m_userSettings;     // NAT settings, while another backend is tried
    // devices
    QListWidget *m_devices;
    PropertyTable *m_deviceProps;
    // all options
    QTableWidget *m_options;
    QPlainTextEdit *m_preview;
    QPlainTextEdit *m_notes;
};
