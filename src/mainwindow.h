// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "runner.h"
#include "vm.h"
#include <QMainWindow>
class QLabel;
class QListWidget;
class QListWidgetItem;
class QMenu;
class QPlainTextEdit;
class QPushButton;
class QStackedWidget;
class QTabWidget;
class QTextBrowser;
class QToolBar;
class QHBoxLayout;
class QVBoxLayout;
class GuestBar;
class ScreenView;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    MainWindow();
    void reload(const QString &select = {});
    void select(const QString &dir);
protected:
    void closeEvent(QCloseEvent *e) override;
private:
    void showCurrent();
    void showScreen();
    void fitScreen();
    void setFull(bool on);
    void screenHint();
    void updateItem(const QString &dir);
    void newVm();
    void importScripts();
    void editVm();
    void viewVm();
    void startVm();
    void powerOff();
    void trashVm();
    void fillMedia();
    void takePicture();
    void savePicture(const QString &name, const QImage &image);
    void openSettings();
    Vm *current();
    Runner *runner(const QString &dir);
    QString overview(const Vm &v, Runner::State s) const;

    QList<Vm> m_vms;
    QHash<QString, Runner *> m_runners;
    QListWidget *m_list;
    QStackedWidget *m_stack;
    QLabel *m_title;
    QTabWidget *m_tabs;
    QTextBrowser *m_overview;
    QPlainTextEdit *m_notes, *m_log;
    QMenu *m_media;
    QToolBar *m_bar;
    QWidget *m_screenPage;
    ScreenView *m_screen;
    QLabel *m_hint, *m_saved;
    GuestBar *m_guest;
    QVBoxLayout *m_detail;
    QHBoxLayout *m_screenRow;
    QPushButton *m_full;
    bool m_fit = false;                   // size the window to the guest once
    QAction *m_start, *m_pause, *m_button, *m_reset, *m_off, *m_edit, *m_open, *m_trash, *m_mediaAction, *m_shot, *m_keysAction;
};
