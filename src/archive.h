// SPDX-License-Identifier: GPL-2.0-or-later
// Writes and reads .tar.zst files, which any tar with zstd can open too.
#pragma once
#include <QFile>
#include <QString>
#include <atomic>
#include <memory>

struct Progress {
    std::atomic<qint64> done = 0, total = 0;    // bytes
    std::atomic<bool> stop = false;
};

class ArchiveWriter {
public:
    ArchiveWriter(const QString &path, Progress *progress);
    ~ArchiveWriter();
    bool add(const QString &name, const QString &file, bool executable = false);
    bool add(const QString &name, const QByteArray &data);
    bool addLink(const QString &name, const QString &target);
    bool finish();                        // without it the file is not whole
    QString error;
private:
    bool header(const QString &name, qint64 size, int mode, char type, const QString &target = {});
    bool write(const char *data, qint64 size, bool end = false);
    struct Zstd;
    std::unique_ptr<Zstd> z;
    QFile m_file;
    Progress *m_progress;
};

class ArchiveReader {
public:
    enum Type { File, Folder, Link };
    ArchiveReader(const QString &path, Progress *progress);
    ~ArchiveReader();
    bool next();                          // false: the end, or an error
    bool extract(const QString &path);    // the current file; runs of zeros take no space
    QByteArray data(qint64 most);
    QString error;
    // the current entry
    QString name, target;
    qint64 size = 0;
    Type type = File;
    bool executable = false;
private:
    bool read(char *to, qint64 size);
    bool skip();
    bool fail(const QString &text);
    struct Zstd;
    std::unique_ptr<Zstd> z;
    QFile m_file;
    Progress *m_progress;
    qint64 m_left = 0, m_pad = 0;
};
