// SPDX-License-Identifier: GPL-2.0-or-later
#include "archive.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QThread>
#include <cstring>
#include <zstd.h>

static QString tr(const char *s) { return QCoreApplication::translate("Archive", s); }
static const qint64 chunk = 1 << 20;

// ---- writing

struct ArchiveWriter::Zstd {
    ZSTD_CCtx *c = ZSTD_createCCtx();
    QByteArray out = QByteArray(qsizetype(ZSTD_CStreamOutSize()), Qt::Uninitialized);
    ~Zstd() { ZSTD_freeCCtx(c); }
};

ArchiveWriter::ArchiveWriter(const QString &path, Progress *progress) : z(new Zstd), m_file(path), m_progress(progress)
{
    ZSTD_CCtx_setParameter(z->c, ZSTD_c_compressionLevel, 3);
    ZSTD_CCtx_setParameter(z->c, ZSTD_c_checksumFlag, 1);
    // refused by a zstd built without threads, which works all the same
    ZSTD_CCtx_setParameter(z->c, ZSTD_c_nbWorkers, qBound(1, QThread::idealThreadCount() / 2, 8));
    if (!m_file.open(QIODevice::WriteOnly))
        error = path + ": " + m_file.errorString();
}
ArchiveWriter::~ArchiveWriter() = default;

bool ArchiveWriter::write(const char *data, qint64 size, bool end)
{
    if (!error.isEmpty())
        return false;
    ZSTD_inBuffer in{data, size_t(size), 0};
    size_t left = 0;
    do {
        ZSTD_outBuffer out{z->out.data(), size_t(z->out.size()), 0};
        left = ZSTD_compressStream2(z->c, &out, &in, end ? ZSTD_e_end : ZSTD_e_continue);
        if (ZSTD_isError(left)) {
            error = QString::fromLatin1(ZSTD_getErrorName(left));
            return false;
        }
        if (m_file.write(z->out.constData(), qint64(out.pos)) != qint64(out.pos)) {
            error = m_file.fileName() + ": " + m_file.errorString();
            return false;
        }
    } while (in.pos < in.size || (end && left));
    return true;
}

static QByteArray block(const QByteArray &name, qint64 size, int mode, char type, const QByteArray &target)
{
    QByteArray h(512, '\0');
    const auto put = [&](int at, int most, const QByteArray &s) { memcpy(h.data() + at, s.constData(), size_t(qMin<qsizetype>(most, s.size()))); };
    const auto octal = [&](int at, int width, qint64 n) { put(at, width, QByteArray::number(n, 8).rightJustified(width - 1, '0')); };
    put(0, 100, name);
    octal(100, 8, mode);
    octal(108, 8, 0);
    octal(116, 8, 0);
    octal(124, 12, size >= (qint64(1) << 33) ? 0 : size);       // the extended header has the real one
    octal(136, 12, QDateTime::currentSecsSinceEpoch());
    memset(h.data() + 148, ' ', 8);
    h[156] = type;
    put(157, 100, target);
    memcpy(h.data() + 257, "ustar\0" "00", 8);
    unsigned sum = 0;
    for (char c : std::as_const(h))
        sum += uchar(c);
    put(148, 7, QByteArray::number(sum, 8).rightJustified(6, '0') + '\0');
    return h;
}

bool ArchiveWriter::header(const QString &name, qint64 size, int mode, char type, const QString &target)
{
    const QByteArray n = name.toUtf8(), t = target.toUtf8();
    QByteArray more;
    const auto record = [&](const QByteArray &key, const QByteArray &value) {
        const QByteArray rest = ' ' + key + '=' + value + '\n';
        qsizetype length = rest.size();
        while (length != rest.size() + QByteArray::number(length).size())
            length = rest.size() + QByteArray::number(length).size();
        more += QByteArray::number(length) + rest;
    };
    const auto plain = [](const QByteArray &s) { return s.size() <= 100 && std::none_of(s.begin(), s.end(), [](char c) { return c & 0x80; }); };
    if (!plain(n))
        record("path", n);
    if (!plain(t))
        record("linkpath", t);
    if (size >= (qint64(1) << 33))
        record("size", QByteArray::number(size));
    if (!more.isEmpty()) {
        const QByteArray h = block("PaxHeader", more.size(), 0644, 'x', {});
        const QByteArray body = more.leftJustified((more.size() + 511) / 512 * 512, '\0');
        if (!write(h.constData(), h.size()) || !write(body.constData(), body.size()))
            return false;
    }
    const QByteArray h = block(n.left(100), size, mode, type, t.left(100));
    return write(h.constData(), h.size());
}

static const QByteArray zeros(1024, '\0');

bool ArchiveWriter::add(const QString &name, const QString &path, bool executable)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        error = path + ": " + f.errorString();
        return false;
    }
    const qint64 size = f.size();
    const QDateTime when = QFileInfo(path).lastModified();
    if (!header(name, size, executable ? 0755 : 0644, '0'))
        return false;
    QByteArray buffer(chunk, Qt::Uninitialized);
    for (qint64 left = size; left > 0;) {
        if (m_progress->stop) {
            error = tr("Cancelled.");
            return false;
        }
        const qint64 n = f.read(buffer.data(), qMin(left, chunk));
        if (n <= 0) {
            error = path + ": " + (n < 0 ? f.errorString() : tr("it became shorter while it was read"));
            return false;
        }
        if (!write(buffer.constData(), n))
            return false;
        left -= n;
        m_progress->done += n;
    }
    QFileInfo now(path);
    if (now.size() != size || now.lastModified() != when) {     // a copy of a disk in use is a broken disk
        error = tr("%1 changed while it was read. Is something else using it?").arg(path);
        return false;
    }
    return write(zeros.constData(), (512 - size % 512) % 512);
}

bool ArchiveWriter::add(const QString &name, const QByteArray &data)
{
    return header(name, data.size(), 0644, '0') && write(data.constData(), data.size())
        && write(zeros.constData(), (512 - data.size() % 512) % 512);
}

bool ArchiveWriter::addLink(const QString &name, const QString &target) { return header(name, 0, 0777, '2', target); }

bool ArchiveWriter::finish()
{
    if (!write(zeros.constData(), 1024, true))
        return false;
    if (!m_file.flush()) {
        error = m_file.fileName() + ": " + m_file.errorString();
        return false;
    }
    m_file.close();
    return true;
}

// ---- reading

struct ArchiveReader::Zstd {
    ZSTD_DCtx *d = ZSTD_createDCtx();
    QByteArray in;
    ZSTD_inBuffer pending{nullptr, 0, 0};
    ~Zstd() { ZSTD_freeDCtx(d); }
};

ArchiveReader::ArchiveReader(const QString &path, Progress *progress) : z(new Zstd), m_file(path), m_progress(progress)
{
    if (!m_file.open(QIODevice::ReadOnly))
        error = path + ": " + m_file.errorString();
    else if (m_file.peek(4) != QByteArray("\x28\xb5\x2f\xfd", 4))
        error = tr("%1 is not a zstd archive.").arg(path);
    m_progress->total = m_file.size();
}
ArchiveReader::~ArchiveReader() = default;

bool ArchiveReader::fail(const QString &text)
{
    if (error.isEmpty())
        error = text;
    return false;
}

bool ArchiveReader::read(char *to, qint64 size)
{
    if (!error.isEmpty())
        return false;
    ZSTD_outBuffer out{to, size_t(size), 0};
    while (out.pos < out.size) {
        if (m_progress->stop)
            return fail(tr("Cancelled."));
        const size_t before = out.pos, taken = z->pending.pos;
        const size_t r = ZSTD_decompressStream(z->d, &out, &z->pending);
        if (ZSTD_isError(r))
            return fail(tr("%1 is damaged: %2").arg(m_file.fileName(), QString::fromLatin1(ZSTD_getErrorName(r))));
        if (out.pos != before || z->pending.pos != taken)
            continue;
        z->in = m_file.read(qint64(ZSTD_DStreamInSize()));      // it wants more
        if (z->in.isEmpty())
            return fail(tr("%1 is not whole: it ends too early.").arg(m_file.fileName()));
        z->pending = {z->in.constData(), size_t(z->in.size()), 0};
        m_progress->done = m_file.pos();
    }
    return true;
}

bool ArchiveReader::skip()
{
    QByteArray buffer(chunk, Qt::Uninitialized);
    for (qint64 left = m_left + m_pad; left > 0; left -= qMin(left, chunk))
        if (!read(buffer.data(), qMin(left, chunk)))
            return false;
    m_left = m_pad = 0;
    return true;
}

static qint64 number(const QByteArray &field)
{
    if (uchar(field[0]) & 0x80) {               // GNU's way for large ones
        qint64 n = uchar(field[0]) & 0x3f;
        for (qsizetype i = 1; i < field.size(); ++i) {
            if (n >> 54)
                return -1;
            n = n << 8 | uchar(field[i]);
        }
        return n;
    }
    bool ok;
    const QByteArray s = field.left(qMax<qsizetype>(0, field.indexOf('\0') < 0 ? field.size() : field.indexOf('\0'))).trimmed();
    const qint64 n = s.isEmpty() ? 0 : s.toLongLong(&ok, 8);
    return s.isEmpty() || ok ? n : -1;
}

bool ArchiveReader::next()
{
    if (!skip())
        return false;
    QHash<QByteArray, QByteArray> more;
    for (;;) {
        QByteArray h(512, Qt::Uninitialized);
        if (!read(h.data(), 512))
            return false;
        if (h == QByteArray(512, '\0'))
            return false;                       // the end
        unsigned sum = 0;
        for (int i = 0; i < 512; ++i)
            sum += i >= 148 && i < 156 ? ' ' : uchar(h[i]);
        const auto text = [&](int at, int most) { return QByteArray(h.constData() + at, qstrnlen(h.constData() + at, size_t(most))); };
        size = number(h.mid(124, 12));
        if (number(h.mid(148, 8)) != qint64(sum) || size < 0)
            return fail(tr("%1 is not a tar archive, or it is damaged.").arg(m_file.fileName()));
        const char kind = h[156];
        if (kind == 'x' || kind == 'g' || kind == 'L' || kind == 'K') {
            m_left = size;
            m_pad = (512 - size % 512) % 512;
            const QByteArray body = data(1 << 20);
            if (!error.isEmpty() || !skip())
                return false;
            if (kind == 'L')
                more["path"] = body.left(body.indexOf('\0') < 0 ? body.size() : body.indexOf('\0'));
            else if (kind == 'K')
                more["linkpath"] = body.left(body.indexOf('\0') < 0 ? body.size() : body.indexOf('\0'));
            else if (kind == 'x')
                for (qsizetype at = 0; at < body.size();) {
                    const qsizetype space = body.indexOf(' ', at), length = body.mid(at, space - at).toLongLong();
                    if (space < 0 || length <= space - at + 1 || at + length > body.size())
                        break;
                    const QByteArray record = body.mid(space + 1, at + length - space - 2);
                    more[record.left(record.indexOf('='))] = record.mid(record.indexOf('=') + 1);
                    at += length;
                }
            continue;
        }
        const QByteArray prefix = h.mid(257, 6) == QByteArray("ustar\0", 6) ? text(345, 155) : QByteArray();
        name = QString::fromUtf8(more.value("path", prefix.isEmpty() ? text(0, 100) : prefix + '/' + text(0, 100)));
        target = QString::fromUtf8(more.value("linkpath", text(157, 100)));
        if (more.contains("size"))
            size = more["size"].toLongLong();
        executable = number(h.mid(100, 8)) & 0100;
        type = kind == '5' ? Folder : kind == '2' ? Link : File;
        if (size < 0 || !(kind == '0' || kind == '\0' || kind == '5' || kind == '2'))
            return fail(tr("%1 has something in it that RetroWorkstation cannot read: %2").arg(m_file.fileName(), name));
        m_left = type == File ? size : 0;
        m_pad = (512 - m_left % 512) % 512;
        return true;
    }
}

QByteArray ArchiveReader::data(qint64 most)
{
    if (m_left > most) {
        fail(tr("%1 is damaged: %2 is too large.").arg(m_file.fileName(), name));
        return {};
    }
    QByteArray b(qsizetype(m_left), Qt::Uninitialized);
    if (!read(b.data(), m_left))
        return {};
    m_left = 0;
    return b;
}

bool ArchiveReader::extract(const QString &path)
{
    QDir().mkpath(QFileInfo(path).path());
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::NewOnly))
        return fail(path + ": " + f.errorString());
    const qint64 all = m_left;
    QByteArray buffer(chunk, Qt::Uninitialized);
    const qint64 piece = 1 << 16;
    const QByteArray none(piece, '\0');
    qint64 at = 0;
    while (m_left > 0) {
        const qint64 n = qMin(m_left, chunk);
        if (!read(buffer.data(), n))
            return false;
        for (qint64 i = 0; i < n; i += piece) {
            const qint64 k = qMin(piece, n - i);
            if (memcmp(buffer.constData() + i, none.constData(), size_t(k)) == 0)
                continue;
            if (!f.seek(at + i) || f.write(buffer.constData() + i, k) != k)
                return fail(path + ": " + f.errorString());
        }
        at += n;
        m_left -= n;
    }
    if (!f.flush() || (f.size() != all && !f.resize(all)))
        return fail(path + ": " + f.errorString());
    if (executable)
        f.setPermissions(f.permissions() | QFile::ExeOwner | QFile::ExeUser | QFile::ExeGroup | QFile::ExeOther);
    return true;
}
