// SPDX-License-Identifier: GPL-2.0-or-later
// A guest's screen with its controls: the Screen tab, or a window of its own.
#pragma once
#include "guestbar.h"
#include "runner.h"
#include "vm.h"
#include <QWidget>
class QHBoxLayout;
class QLabel;
class QPushButton;
class QVBoxLayout;
class ScreenView;

class ScreenPanel : public QWidget {
    Q_OBJECT
public:
    explicit ScreenPanel(const QString &moveText, QWidget *parent = nullptr);
    void say(const QString &text);        // in place of the hint, for a while
    void hint();
    void fitWindow();                     // to the guest's own size, or as near as the desktop allows
    ScreenView *view;
    QHBoxLayout *row;
    QPushButton *move, *fit, *full;
protected:
    bool eventFilter(QObject *o, QEvent *e) override;
private:
    void showSize();
    QLabel *m_hint;
    QString m_said;
};

class GuestWindow : public QWidget {
    Q_OBJECT
public:
    GuestWindow(const Vm &vm, Runner *r, QWidget *parent = nullptr);
    void update();                        // the runner's state changed
    void dismiss();                       // closes it without asking to be docked
    const Vm vm;
    ScreenPanel *panel;
signals:
    void dock();                          // back into the main window; closing it means this too
    void pause();
    void reset();
    void powerOff();
    void screenshot(bool copy);
protected:
    void closeEvent(QCloseEvent *e) override;
private:
    void fit();
    void setFull(bool on);
    QPointer<Runner> m_runner;
    GuestBar *m_bar;
    QWidget *m_controls;
    QHBoxLayout *m_row;
    QPushButton *m_pause, *m_reset, *m_off;
    bool m_fitted = false, m_dismissed = false;
};
