#include "reader.h"
#include "sysfs.h"

#include <QElapsedTimer>
#include <QFile>

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>

AdcReader::AdcReader(const QString &device, bool sixteen, const QString &outFile,
                     double maxSeconds, QObject *parent)
    : QThread(parent), m_dev(device), m_out(outFile), m_sixteen(sixteen), m_maxSeconds(maxSeconds)
{
}

void AdcReader::run()
{
    int fd = ::open(m_dev.toLocal8Bit().constData(), O_RDONLY);
    if (fd < 0) {
        emit failed(QString("Could not open %1: %2").arg(m_dev, strerror(errno)));
        return;
    }

    QFile out;
    if (!m_out.isEmpty()) {
        out.setFileName(m_out);
        if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            emit failed(QString("Could not create %1").arg(m_out));
            ::close(fd);
            return;
        }
    }

    const int chunk = 1 << 20; // 1 MiB
    QByteArray buf(chunk, Qt::Uninitialized);
    const int fullScale = m_sixteen ? 65535 : 255;

    QElapsedTimer total, window;
    total.start();
    window.start();

    AdcStats s;
    s.sixteen = m_sixteen;
    s.hist.fill(0, 256);
    s.min = fullScale;
    s.max = 0;
    double sum = 0;
    qint64 winBytes = 0, totalBytes = 0;

    while (!m_stop) {
        ssize_t n = ::read(fd, buf.data(), chunk);
        if (n < 0) {
            if (errno == EINTR) continue;
            emit failed(QString("Read error: %1").arg(strerror(errno)));
            break;
        }
        if (n == 0) continue;

        if (out.isOpen() && out.write(buf.constData(), n) != n) {
            emit failed("Error writing file (disk full?)");
            break;
        }
        totalBytes += n;
        winBytes += n;

        if (m_sixteen) {
            const quint16 *w = reinterpret_cast<const quint16 *>(buf.constData());
            const qint64 cnt = n / 2;
            for (qint64 i = 0; i < cnt; ++i) {
                int v = w[i];
                if (v < s.min) s.min = v;
                if (v > s.max) s.max = v;
                sum += v;
                s.hist[v >> 8]++;
                if (v == 0) s.clipLow++;
                else if (v == 65535) s.clipHigh++;
            }
            s.nsamp += cnt;
        } else {
            const quint8 *b = reinterpret_cast<const quint8 *>(buf.constData());
            for (ssize_t i = 0; i < n; ++i) {
                int v = b[i];
                if (v < s.min) s.min = v;
                if (v > s.max) s.max = v;
                sum += v;
                s.hist[v]++;
                if (v == 0) s.clipLow++;
                else if (v == 255) s.clipHigh++;
            }
            s.nsamp += n;
        }

        const qint64 ms = window.elapsed();
        if (ms >= 250) {
            s.mean = s.nsamp ? sum / s.nsamp : 0;
            s.msps = (winBytes / (m_sixteen ? 2.0 : 1.0)) / (ms * 1000.0);
            s.totalBytes = totalBytes;
            s.elapsed = total.elapsed() / 1000.0;
            const int waveLen = 2000;
            s.wave.resize(waveLen);
            if (m_sixteen) {
                const quint16 *w = reinterpret_cast<const quint16 *>(buf.constData());
                for (int i = 0; i < waveLen && i < n / 2; ++i) s.wave[i] = w[i];
            } else {
                const quint8 *b = reinterpret_cast<const quint8 *>(buf.constData());
                for (int i = 0; i < waveLen && i < n; ++i) s.wave[i] = b[i];
            }
            emit stats(s);

            s = AdcStats();
            s.sixteen = m_sixteen;
            s.hist.fill(0, 256);
            s.min = fullScale;
            s.max = 0;
            sum = 0;
            winBytes = 0;
            window.restart();
        }

        if (m_maxSeconds > 0 && total.elapsed() / 1000.0 >= m_maxSeconds)
            break;
    }

    if (out.isOpen()) out.close();
    ::close(fd);
}

void AutoLevel::run()
{
    const QString dev = "/dev/" + m_card;
    const int readlen = 2048 * 1024;
    QByteArray buf(readlen, Qt::Uninitialized);
    int best = 0;

    for (int level = 0; level <= 31; ++level) {
        if (int e = Sysfs::writeParam(m_card, "level", level)) {
            emit failed(QString("No permission to change 'level' (%1). "
                                "Install the udev rules from install-cxadc.sh.").arg(strerror(e)));
            return;
        }
        // The driver only applies parameters when the device is opened
        int fd = ::open(dev.toLocal8Bit().constData(), O_RDONLY);
        if (fd < 0) {
            emit failed(QString("Could not open %1: %2").arg(dev, strerror(errno)));
            return;
        }
        ssize_t n = ::read(fd, buf.data(), readlen);
        ::close(fd);
        if (n <= 0) {
            emit failed("Failed to read from device");
            return;
        }

        int over = 0, low = m_sixteen ? 65535 : 255, high = 0;
        if (m_sixteen) {
            const quint16 *w = reinterpret_cast<const quint16 *>(buf.constData());
            for (ssize_t i = 0; i < n / 2; ++i) {
                int v = w[i];
                low = qMin(low, v); high = qMax(high, v);
                if (v < 0x0800 || v > 0xf800) over++;
                if (v == 0 || v == 0xffff) over += readlen / 50000;
            }
        } else {
            const quint8 *b = reinterpret_cast<const quint8 *>(buf.constData());
            for (ssize_t i = 0; i < n; ++i) {
                int v = b[i];
                low = qMin(low, v); high = qMax(high, v);
                if (v < 0x08 || v > 0xf8) over++;
                if (v == 0 || v == 0xff) over += readlen / 50000;
            }
        }
        emit progress(QString("level %1: low %2 high %3 clipped %4").arg(level).arg(low).arg(high).arg(over));
        if (over >= 20)
            break;
        best = level;
    }
    Sysfs::writeParam(m_card, "level", best);
    m_result = best;
    emit progress(QString("→ Best level without clipping: %1").arg(best));
}
