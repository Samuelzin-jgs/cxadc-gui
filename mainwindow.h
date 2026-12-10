#pragma once
#include <QMainWindow>
#include <QMap>
#include <QPointer>
#include "reader.h"

class QComboBox;
class QSpinBox;
class QSlider;
class QCheckBox;
class QLabel;
class QPushButton;
class QPlainTextEdit;
class QLineEdit;
class QDoubleSpinBox;
class QTimer;
class QProcess;
class HistogramWidget;
class WaveformWidget;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

private slots:
    void refreshCards();
    void loadFromCard();
    void applyAll();
    void onParamChanged();
    void updateRateLabel();
    void toggleMonitor();
    void toggleRecord();
    void runAutoLevel();
    void savePersistent();
    void removePersistent();
    void previewVideo(bool pal);
    void onStats(const AdcStats &s);
    void switchDriver();
    void setBootDriver();
    void refreshDriverState();
    void applyCx88Format();

private:
    QString card() const;
    QMap<QString, int> currentValues() const;
    void setUiFromValues(const QMap<QString, int> &v);
    bool writeValues(const QMap<QString, int> &v);
    void log(const QString &s);
    void stopReader();
    void startReader(const QString &outFile, double maxSec);
    void updatePermLabel();
    void setControlsBusy(bool busy);

    // driver
    QComboBox *m_drvActive, *m_drvBoot, *m_cx88Fmt;
    QLabel *m_drvStatus;

    // card selection
    QComboBox *m_card;
    QLabel *m_perm;

    // parameters
    QComboBox *m_vmux, *m_audsel, *m_tenbit, *m_fscMode, *m_crystalPreset;
    QSlider *m_levelSl, *m_offsetSl;
    QSpinBox *m_level, *m_offset, *m_fscMHz, *m_fscHz, *m_crystal, *m_latency;
    QCheckBox *m_sixdb, *m_autoApply;
    QLabel *m_rate;
    QPushButton *m_apply, *m_reload, *m_autoLevelBtn;

    // monitor
    QPushButton *m_monBtn, *m_pvPal, *m_pvNtsc;
    QLabel *m_statLbl;
    HistogramWidget *m_hist;
    WaveformWidget *m_wave;

    // recording
    QLineEdit *m_outFile;
    QDoubleSpinBox *m_recSecs;
    QPushButton *m_recBtn;
    QLabel *m_recLbl;

    QPlainTextEdit *m_log;

    QPointer<AdcReader> m_reader;
    bool m_recording = false;
    QPointer<AutoLevel> m_autoLevel;
    QPointer<QProcess> m_ffplay;
    QTimer *m_restartTimer;
    bool m_loading = false;
};
