// SPDX-License-Identifier: GPL-2.0-or-later
// Every page edits the same option list and reads it again when shown.
#pragma once
#include "lemu.h"
#include "network.h"
#include "ui.h"
#include "vm.h"
#include <QDialog>
class ControllerBox;
class QCheckBox;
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
    QWidget *devicePage();
    QWidget *optionsPage();
    QWidget *notesPage();
    void refresh();
    void lock();
    void findLemu();
    void changeMachine();
    void fillStorage();
    void fillDevices(int select = -1);
    void showDevice();
    void addDevice();
    void fillOptions(int select = -1);
    void preview();
    DriveInfo currentDrive() const;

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
    QComboBox *m_machine, *m_cpu, *m_vga, *m_display, *m_place, *m_direct;
    QSpinBox *m_smp, *m_sockets, *m_cores, *m_threads;
    QCheckBox *m_layout;                        // sockets, cores and threads are chosen
    QWidget *m_layoutBox;
    QLabel *m_layoutNote;
    void fillCpus();
    QLabel *m_lemuNote, *m_directNote;
    void fillDirect();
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
    QComboBox *m_position, *m_on;               // m_on: the selected drive's controller
    QLabel *m_onLabel, *m_whereLabel;
    ControllerBox *m_controllers;
    void fillPositions();
    // network
    NetworkBox *m_network;
    // devices
    QListWidget *m_devices;
    PropertyTable *m_deviceProps;
    // all options
    QTableWidget *m_options;
    QPlainTextEdit *m_preview;
    QPlainTextEdit *m_notes;
};
