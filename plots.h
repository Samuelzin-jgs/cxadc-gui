#pragma once
#include <QPainter>
#include <QPainterPath>
#include <QWidget>
#include <QVector>
#include <cmath>

class HistogramWidget : public QWidget {
public:
    explicit HistogramWidget(QWidget *p = nullptr) : QWidget(p) { setMinimumHeight(140); }
    void setData(const QVector<quint32> &h) { m_h = h; update(); }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.fillRect(rect(), QColor(20, 22, 26));
        const int w = width(), h = height();
        // 25% grid lines
        p.setPen(QColor(60, 64, 72));
        for (int i = 1; i < 4; ++i) p.drawLine(w * i / 4, 0, w * i / 4, h);
        if (m_h.size() != 256) return;
        double mx = 0;
        for (quint32 v : m_h) mx = std::max(mx, std::log10(1.0 + v));
        if (mx <= 0) return;
        const double bw = w / 256.0;
        for (int i = 0; i < 256; ++i) {
            const double v = std::log10(1.0 + m_h[i]) / mx;
            QColor c = (i == 0 || i == 255) ? QColor(230, 70, 60)
                     : (i < 8 || i > 247)  ? QColor(230, 170, 50)
                                            : QColor(80, 170, 240);
            p.fillRect(QRectF(i * bw, h - v * h, std::max(1.0, bw), v * h), c);
        }
        p.setPen(QColor(200, 200, 200));
        p.drawText(4, 14, "Histogram (log scale)");
    }

private:
    QVector<quint32> m_h;
};

class WaveformWidget : public QWidget {
public:
    explicit WaveformWidget(QWidget *p = nullptr) : QWidget(p) { setMinimumHeight(160); }
    void setData(const QVector<quint16> &w, int fullScale) { m_w = w; m_fs = fullScale; update(); }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.fillRect(rect(), QColor(20, 22, 26));
        const int w = width(), h = height();
        p.setPen(QPen(QColor(70, 74, 82), 1, Qt::DashLine));
        p.drawLine(0, h / 2, w, h / 2);
        if (m_w.isEmpty()) return;
        QPainterPath path;
        for (int i = 0; i < m_w.size(); ++i) {
            const double x = double(i) * w / (m_w.size() - 1);
            const double y = h - double(m_w[i]) / m_fs * h;
            if (i == 0) path.moveTo(x, y); else path.lineTo(x, y);
        }
        p.setPen(QPen(QColor(110, 230, 140), 1));
        p.drawPath(path);
        p.setPen(QColor(200, 200, 200));
        p.drawText(4, 14, QString("Waveform (%1 samples)").arg(m_w.size()));
    }

private:
    QVector<quint16> m_w;
    int m_fs = 255;
};
