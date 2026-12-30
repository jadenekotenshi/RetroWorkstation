// SPDX-License-Identifier: GPL-2.0-or-later
// A VM's network cards, for Edit and for the wizard.
#pragma once
#include "lemu.h"
#include "options.h"
#include <QWidget>
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QTableWidget;

struct Forward { QString proto, hostAddr, hostPort, guestAddr, guestPort; };
bool parseForward(const QString &text, Forward *f);
QString forwardText(const Forward &f);

class NetworkBox : public QWidget {
    Q_OBJECT
public:
    explicit NetworkBox(OptionList *options, QWidget *parent = nullptr);
    // Knows the cards. If it runs the VM, connections it does not have are grey.
    void setLemu(const QSharedPointer<Lemu> &l, bool runsIt) { m_lemu = l; m_runsIt = runsIt; }
    void fill(int select = 0);
    QComboBox *backend, *model;
    QTableWidget *forwards;
private:
    void showCard();
    void setBackend(const QString &type);
    void setCard(const QString &key, const QString &value);
    void saveForwards();
    NetInfo currentNic() const;
    OptionList *m_o;
    QSharedPointer<Lemu> m_lemu;
    bool m_runsIt = false, m_loading = false;
    QListWidget *m_nics;
    QWidget *m_nicBox;
    QLineEdit *m_ifname, *m_mac;
    QLabel *m_ifLabel;
    QWidget *m_forwardBox;
    QHash<QString, QString> m_userSettings;     // NAT settings, while another backend is tried
};
