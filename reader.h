#pragma once
#include <QThread>
#include <QVector>
#include <QMetaType>
#include <atomic>

struct AdcStats {
    bool sixteen = false;
    int min = 0, max = 0;
    double mean = 0;           // in sample units
    qint64 clipLow = 0, clipHigh = 0, nsamp = 0;
    double msps = 0;           // measured rate (million samples/s)
    qint64 totalBytes = 0;     // total bytes read since start
    double elapsed = 0;        // seconds since start
    QVector<quint32> hist;     // 256 bins
    QVector<quint16> wave;     // sample excerpt for the scope view
};
Q_DECLARE_METATYPE(AdcStats)

// Continuously reads /dev/cxadcN. Optionally records to a file.
class AdcReader : public QThread {
    Q_OBJECT
public:
    AdcReader(const QString &device, bool sixteen, const QString &outFile = QString(),
              double maxSeconds = 0, QObject *parent = nullptr);
    void stop() { m_stop = true; }

signals:
    void stats(const AdcStats &s);
    void failed(const QString &msg);

protected:
    void run() override;

private:
    QString m_dev, m_out;
    bool m_sixteen;
    double m_maxSeconds;
    std::atomic<bool> m_stop{false};
};

// Automatic gain adjustment (same algorithm as leveladj).
class AutoLevel : public QThread {
    Q_OBJECT
public:
    AutoLevel(const QString &card, bool sixteen, QObject *parent = nullptr)
        : QThread(parent), m_card(card), m_sixteen(sixteen) {}
    int result() const { return m_result; }

signals:
    void progress(const QString &line);
    void failed(const QString &msg);

protected:
    void run() override;

private:
    QString m_card;
    bool m_sixteen;
    int m_result = -1;
};
