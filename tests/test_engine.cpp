// SPDX-License-Identifier: GPL-2.0-or-later
// Starts IRIS, es40 and Previous on empty disks: do they take the config
// files, can they be controlled, do they end when asked?
#include "runner.h"
#include <QDir>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

class TestEngine : public QObject {
    Q_OBJECT
    Emulators emus;
    QList<Template> all;
    QTemporaryDir tmp;
private slots:
    void initTestCase() {
        emus.folders = qEnvironmentVariable("RW_TEST_ENGINES").split(':', Qt::SkipEmptyParts);
        if (emus.folders.isEmpty())
            QSKIP("RW_TEST_ENGINES is not set");
    }
    void run_data() {
        all = loadTemplates();
        QTest::addColumn<QString>("engine");
        QTest::addColumn<QString>("id");
        for (const Template &t : all)
            for (const QString &e : Engine::choices(t.instantiate()))
                if (!e.isEmpty())
                    QTest::newRow(qPrintable(e + ": " + t.id)) << e << t.id;
    }
    void run() {
        QFETCH(QString, engine);
        QFETCH(QString, id);
        const QString program = Engine::find(engine, emus);
        if (program.isEmpty())
            QSKIP("not here");
        Vm v;
        for (const Template &t : all)
            if (t.id == id)
                v = t.instantiate();
        v.dir = tmp.path() + '/' + engine + '-' + QString(id).replace('/', '-');
        v.engine = engine;
        QDir().mkpath(v.dir);
        // no windows or sound: this may run on a desk someone is working at
        if (engine == "iris") {
            v.settings.set("headless", "on");
            v.settings.set("no_audio", "on");
        } else if (engine == "es40")
            v.settings.set("gui/class", "null");
        for (const DriveInfo &d : v.options.drives())
            if (d.role == FileRef::Disk) {
                v.options.setDriveFile(d, "disk.raw", "raw");
                QFile f(v.path("disk.raw"));
                QVERIFY(f.open(QIODevice::WriteOnly) && f.resize(64 << 20));
            }
        const QString roms = qEnvironmentVariable("RW_TEST_ROMS");
        for (const FileRef &f : v.missing()) {
            QDir().mkpath(QFileInfo(v.path(f.path)).path());
            if (f.role == FileRef::Cdrom || f.role == FileRef::Floppy) {
                QFile blank(v.path(f.path));
                QVERIFY(blank.open(QIODevice::WriteOnly) && blank.resize(f.role == FileRef::Floppy ? 1474560 : 4 << 20));
            } else if (!QFile::copy(roms + '/' + QFileInfo(f.path).fileName(), v.path(f.path)))
                QSKIP(qPrintable("needs " + f.path));
        }
        QString e;
        Launch l;
        l.vgaBios = Emulators(qEnvironmentVariable("RW_TEST_LEMU").split(':', Qt::SkipEmptyParts)).vgaBios();
        QVERIFY2(Engine::prepare(v, program, &l, &e), qPrintable(e));
        if (engine == "previous") {
            l.environment["SDL_VIDEO_DRIVER"] = "dummy";
            l.environment["SDL_AUDIO_DRIVER"] = "dummy";
        }
        Runner r(v.dir);
        QSignalSpy failed(&r, &Runner::failed);
        QVERIFY2(r.start(l, &e), qPrintable(e));
        QTRY_VERIFY_WITH_TIMEOUT(r.state() == Runner::Running || failed.size(), 15000);
        QTest::qWait(1500);
        QFile log(r.logFile());
        QVERIFY(log.open(QIODevice::ReadOnly));
        const QByteArray said = log.readAll();
        if (qEnvironmentVariableIsSet("RW_TEST_LOGS"))
            qInfo().noquote() << said.left(6000);
        QVERIFY2(failed.isEmpty(), said.constData());
        QCOMPARE(r.state(), Runner::Running);
        for (const char *bad : {"unknown field", "is ignored", "not read by", "WARNING: unknown"})
            QVERIFY2(!said.contains(bad), said.constData());
        {
            Runner second(v.dir);                // as after RetroWorkstation was closed
            QVERIFY(second.attach());
            QTRY_COMPARE_WITH_TIMEOUT(second.state(), Runner::Running, 5000);
        }
        if (r.controlled()) {
            auto media = QSharedPointer<QList<Medium>>::create();  // replies may come late
            r.media([media](const QList<Medium> &m) { *media = m; });
            QTRY_VERIFY(!media->isEmpty());
            QFile cd(v.path("some disc.iso"));
            QVERIFY(cd.open(QIODevice::WriteOnly) && cd.resize(4 << 20));
            cd.close();
            for (const Medium &m : *media)
                if (!m.device.contains("fd"))
                    r.insert(m, cd.fileName());
            QTRY_VERIFY_WITH_TIMEOUT((r.media([media](const QList<Medium> &m) { *media = m; }), std::any_of(media->begin(), media->end(),
                [&](const Medium &m) { return m.file.endsWith("some disc.iso"); })), 8000);
        }
        r.powerOff();
        if (engine == "previous") {             // it asks in its window; nobody answers here
            QTest::qWait(1000);
            QCOMPARE(r.state(), Runner::Running);
            QVERIFY(r.askedOff());
            r.powerOff(true);
        }
        QTRY_COMPARE_WITH_TIMEOUT(r.state(), Runner::Stopped, 12000);
        QVERIFY(failed.isEmpty());
        QVERIFY(!QFile::exists(v.dir + "/run.json"));
    }
};
QTEST_GUILESS_MAIN(TestEngine)
#include "test_engine.moc"
