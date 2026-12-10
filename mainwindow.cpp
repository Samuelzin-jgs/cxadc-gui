#include "mainwindow.h"
#include "plots.h"
#include "sysfs.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QRegularExpression>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QSlider>
#include <QSpinBox>
#include <QSplitter>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <cstring>
#include <fcntl.h>
#include <linux/videodev2.h>
#include <sys/ioctl.h>
#include <unistd.h>

static QString boundDriver();
static QStringList setCx88FullFrame(int lines525);

// Driver defaults (cxadc.c, default_*)
static const QMap<QString, int> kDefaults = {
    {"vmux", 1}, {"audsel", -1}, {"level", 16}, {"sixdb", 0}, {"center_offset", 8},
    {"tenbit", 0}, {"tenxfsc", 0}, {"crystal", 28636363}, {"latency", -1}};

static QLabel *hint(const QString &t)
{
    auto *l = new QLabel(t);
    l->setWordWrap(true);
    l->setStyleSheet("color: gray; font-size: 9pt;");
    return l;
}

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent)
{
    setWindowTitle("CXADC Control");
    resize(1200, 780);

    m_restartTimer = new QTimer(this);
    m_restartTimer->setSingleShot(true);
    m_restartTimer->setInterval(300);
    connect(m_restartTimer, &QTimer::timeout, this, [this] {
        if (m_reader && !m_recording) { stopReader(); startReader(QString(), 0); }
    });

    // ---------- Left panel: card + parameters ----------
    auto *left = new QWidget;
    auto *lv = new QVBoxLayout(left);

    auto *drvBox = new QGroupBox("Driver");
    auto *dF = new QFormLayout(drvBox);
    m_drvActive = new QComboBox;
    m_drvActive->addItem("cxadc — raw RF capture", "cxadc");
    m_drvActive->addItem("cx88 — TV/video (V4L2, kernel default)", "cx88");
    m_drvBoot = new QComboBox;
    m_drvBoot->addItem("cxadc", "cxadc");
    m_drvBoot->addItem("cx88", "cx88");
    m_drvStatus = new QLabel;
    m_drvStatus->setWordWrap(true);
    dF->addRow("Active driver:", m_drvActive);
    dF->addRow("Driver at boot:", m_drvBoot);
    m_cx88Fmt = new QComboBox;
    m_cx88Fmt->addItem("720x480 — active picture (stock)", 480);
    m_cx88Fmt->addItem("720x486 — SMPTE active picture", 486);
    m_cx88Fmt->addItem("720x525 — full frame with VBI", 525);
    {
        const int saved = QSettings("cxadc-gui", "cxadc-gui").value("cx88/lines", 480).toInt();
        const int idx = m_cx88Fmt->findData(saved);
        m_cx88Fmt->setCurrentIndex(idx >= 0 ? idx : 0);
    }
    dF->addRow("cx88 format (NTSC/PAL-M):", m_cx88Fmt);
    dF->addRow(hint("486 and 525 lines need the patched cx88 driver (cx88-fullraster/ in the "
                    "repository); the stock driver stops at 480. 625-line standards always use 720x576."));
    dF->addRow(m_drvStatus);
    lv->addWidget(drvBox);

    auto *cardBox = new QGroupBox("Card");
    auto *cl = new QGridLayout(cardBox);
    m_card = new QComboBox;
    auto *refresh = new QPushButton("Refresh");
    m_perm = new QLabel;
    m_perm->setWordWrap(true);
    cl->addWidget(m_card, 0, 0);
    cl->addWidget(refresh, 0, 1);
    cl->addWidget(m_perm, 1, 0, 1, 2);
    lv->addWidget(cardBox);

    // Entrada
    auto *inBox = new QGroupBox("Input");
    auto *inF = new QFormLayout(inBox);
    m_vmux = new QComboBox;
    for (int i = 0; i < 4; ++i) m_vmux->addItem(QString("vmux %1").arg(i), i);
    inF->addRow("Input (vmux):", m_vmux);
    inF->addRow(hint("Selects the physical input. Try each one until you see a 'flash' when plugging in the signal."));
    m_audsel = new QComboBox;
    m_audsel->addItem("-1 — not used", -1);
    for (int i = 0; i < 4; ++i) m_audsel->addItem(QString("%1").arg(i), i);
    inF->addRow("Audio mux (audsel):", m_audsel);
    inF->addRow(hint("Only for cards with an external audio mux on the GPIO pins. Applied when the module is reloaded."));
    lv->addWidget(inBox);

    // Ganho
    auto *gBox = new QGroupBox("Gain and offset");
    auto *gF = new QFormLayout(gBox);
    auto *lvlRow = new QHBoxLayout;
    m_levelSl = new QSlider(Qt::Horizontal);
    m_levelSl->setRange(0, 31);
    m_level = new QSpinBox;
    m_level->setRange(0, 31);
    lvlRow->addWidget(m_levelSl);
    lvlRow->addWidget(m_level);
    gF->addRow("Digital gain (level):", lvlRow);
    m_sixdb = new QCheckBox("Extra +6 dB gain (sixdb)");
    gF->addRow(m_sixdb);
    auto *offRow = new QHBoxLayout;
    m_offsetSl = new QSlider(Qt::Horizontal);
    m_offsetSl->setRange(0, 255);
    m_offset = new QSpinBox;
    m_offset->setRange(0, 255);
    offRow->addWidget(m_offsetSl);
    offRow->addWidget(m_offset);
    gF->addRow("DC center (center_offset):", offRow);
    m_autoLevelBtn = new QPushButton("Automatic gain adjustment (leveladj)");
    gF->addRow(m_autoLevelBtn);
    lv->addWidget(gBox);

    // Amostragem
    auto *sBox = new QGroupBox("Sampling");
    auto *sF = new QFormLayout(sBox);
    m_tenbit = new QComboBox;
    m_tenbit->addItem("0 — 8-bit raw (8×Fsc)", 0);
    m_tenbit->addItem("1 — 16-bit filtered (rate ÷2)", 1);
    sF->addRow("Format (tenbit):", m_tenbit);
    m_fscMode = new QComboBox;
    m_fscMode->addItem("0 — Crystal frequency (1×)", 0);
    m_fscMode->addItem("1 — Crystal × 1.25", 1);
    m_fscMode->addItem("2 — ~40 MHz (crystal × 1.397)", 2);
    m_fscMode->addItem("Custom in MHz (10–99)", 10);
    m_fscMode->addItem("Custom in Hz", 100);
    sF->addRow("Rate (tenxfsc):", m_fscMode);
    m_fscMHz = new QSpinBox;
    m_fscMHz->setRange(10, 99);
    m_fscMHz->setSuffix(" MHz");
    m_fscHz = new QSpinBox;
    m_fscHz->setRange(100, 99999999);
    m_fscHz->setSingleStep(1000);
    m_fscHz->setGroupSeparatorShown(true);
    m_fscHz->setSuffix(" Hz");
    m_fscHz->setValue(14318181);
    auto *fscRow = new QHBoxLayout;
    fscRow->addWidget(m_fscMHz);
    fscRow->addWidget(m_fscHz);
    sF->addRow("Value:", fscRow);
    m_crystalPreset = new QComboBox;
    m_crystalPreset->addItem("28.636363 MHz (stock)", 28636363);
    m_crystalPreset->addItem("40 MHz", 40000000);
    m_crystalPreset->addItem("50 MHz", 50000000);
    m_crystalPreset->addItem("54 MHz", 54000000);
    m_crystalPreset->addItem("Other…", 0);
    m_crystal = new QSpinBox;
    m_crystal->setRange(1000000, 60000000);
    m_crystal->setGroupSeparatorShown(true);
    m_crystal->setSuffix(" Hz");
    auto *crRow = new QHBoxLayout;
    crRow->addWidget(m_crystalPreset);
    crRow->addWidget(m_crystal);
    sF->addRow("Crystal (crystal):", crRow);
    sF->addRow(hint("The crystal value is only used to compute custom rates (tenxfsc ≥ 10)."));
    m_rate = new QLabel;
    m_rate->setStyleSheet("font-weight: bold;");
    sF->addRow("Effective rate:", m_rate);
    lv->addWidget(sBox);

    // PCI
    auto *pBox = new QGroupBox("PCI");
    auto *pF = new QFormLayout(pBox);
    m_latency = new QSpinBox;
    m_latency->setRange(-1, 255);
    m_latency->setSpecialValueText("-1 (don't change)");
    pF->addRow("Latency timer (latency):", m_latency);
    pF->addRow(hint("Applied when the module loads: save as boot default and reload."));
    lv->addWidget(pBox);

    // Actions
    auto *aBox = new QGroupBox("Apply");
    auto *aL = new QGridLayout(aBox);
    m_autoApply = new QCheckBox("Apply automatically on change");
    m_autoApply->setChecked(true);
    m_apply = new QPushButton("Apply now");
    auto *defaults = new QPushButton("Restore defaults");
    auto *reread = new QPushButton("Re-read from card");
    auto *save = new QPushButton("Save as boot default");
    auto *unsave = new QPushButton("Remove boot default");
    m_reload = new QPushButton("Reload cxadc module");
    aL->addWidget(m_autoApply, 0, 0, 1, 2);
    aL->addWidget(m_apply, 1, 0);
    aL->addWidget(reread, 1, 1);
    aL->addWidget(defaults, 2, 0);
    aL->addWidget(m_reload, 2, 1);
    aL->addWidget(save, 3, 0);
    aL->addWidget(unsave, 3, 1);
    aL->addWidget(hint("The driver applies the parameters whenever /dev/cxadcN is opened, "
                       "so they take effect on the next capture. The monitor reopens the device automatically."),
                  4, 0, 1, 2);
    lv->addWidget(aBox);
    lv->addStretch();

    auto *scroll = new QScrollArea;
    scroll->setWidget(left);
    scroll->setWidgetResizable(true);
    scroll->setMinimumWidth(460);

    // ---------- Painel direito: abas ----------
    auto *tabs = new QTabWidget;

    auto *mon = new QWidget;
    auto *mv = new QVBoxLayout(mon);
    auto *monBtns = new QHBoxLayout;
    m_monBtn = new QPushButton("▶ Start monitor");
    m_pvPal = new QPushButton("PAL video preview (ffplay)");
    m_pvNtsc = new QPushButton("NTSC video preview (ffplay)");
    monBtns->addWidget(m_monBtn);
    monBtns->addStretch();
    monBtns->addWidget(m_pvPal);
    monBtns->addWidget(m_pvNtsc);
    mv->addLayout(monBtns);
    m_statLbl = new QLabel("Monitor stopped.");
    m_statLbl->setTextFormat(Qt::RichText);
    m_statLbl->setStyleSheet("font-family: monospace;");
    mv->addWidget(m_statLbl);
    m_wave = new WaveformWidget;
    m_hist = new HistogramWidget;
    mv->addWidget(m_wave, 3);
    mv->addWidget(m_hist, 2);
    tabs->addTab(mon, "Level monitor");

    auto *rec = new QWidget;
    auto *rF = new QFormLayout(rec);
    auto *fRow = new QHBoxLayout;
    m_outFile = new QLineEdit(QDir::homePath() + "/capture.u8");
    auto *browse = new QPushButton("…");
    fRow->addWidget(m_outFile);
    fRow->addWidget(browse);
    rF->addRow("File:", fRow);
    m_recSecs = new QDoubleSpinBox;
    m_recSecs->setRange(0, 86400);
    m_recSecs->setDecimals(1);
    m_recSecs->setSpecialValueText("unlimited");
    m_recSecs->setSuffix(" s");
    rF->addRow("Duration:", m_recSecs);
    m_recBtn = new QPushButton("● Record");
    rF->addRow(m_recBtn);
    m_recLbl = new QLabel;
    rF->addRow(m_recLbl);
    rF->addRow(hint("Records raw samples (.u8 for 8-bit, .u16 for 16-bit), like `cat /dev/cxadc0 > file`. "
                    "~28.6 MB/s in the default mode. For FLAC, use the tools in the cxadc repository (CXADC-Compression-Scripts)."));
    tabs->addTab(rec, "Recording");

    m_log = new QPlainTextEdit;
    m_log->setReadOnly(true);
    tabs->addTab(m_log, "Log");

    auto *split = new QSplitter;
    split->addWidget(scroll);
    split->addWidget(tabs);
    split->setStretchFactor(1, 1);
    setCentralWidget(split);

    // ---------- Connections ----------
    connect(refresh, &QPushButton::clicked, this, &MainWindow::refreshCards);
    connect(m_card, &QComboBox::currentIndexChanged, this, [this] {
        stopReader();
        updatePermLabel();
        loadFromCard();
    });

    connect(m_levelSl, &QSlider::valueChanged, m_level, &QSpinBox::setValue);
    connect(m_level, &QSpinBox::valueChanged, m_levelSl, &QSlider::setValue);
    connect(m_offsetSl, &QSlider::valueChanged, m_offset, &QSpinBox::setValue);
    connect(m_offset, &QSpinBox::valueChanged, m_offsetSl, &QSlider::setValue);

    connect(m_crystalPreset, &QComboBox::currentIndexChanged, this, [this] {
        int v = m_crystalPreset->currentData().toInt();
        if (v > 0) m_crystal->setValue(v);
    });
    connect(m_crystal, &QSpinBox::valueChanged, this, [this](int v) {
        int idx = m_crystalPreset->findData(v);
        QSignalBlocker b(m_crystalPreset);
        m_crystalPreset->setCurrentIndex(idx >= 0 ? idx : m_crystalPreset->count() - 1);
    });
    connect(m_fscMode, &QComboBox::currentIndexChanged, this, [this] {
        int m = m_fscMode->currentData().toInt();
        m_fscMHz->setVisible(m == 10);
        m_fscHz->setVisible(m == 100);
    });
    connect(m_tenbit, &QComboBox::currentIndexChanged, this, [this] {
        QString f = m_outFile->text();
        bool s = m_tenbit->currentData().toInt() == 1;
        if (s && f.endsWith(".u8")) m_outFile->setText(f.left(f.size() - 3) + ".u16");
        if (!s && f.endsWith(".u16")) m_outFile->setText(f.left(f.size() - 4) + ".u8");
    });

    for (QComboBox *c : {m_vmux, m_audsel, m_tenbit, m_fscMode})
        connect(c, &QComboBox::currentIndexChanged, this, &MainWindow::onParamChanged);
    for (QSpinBox *s : {m_level, m_offset, m_fscMHz, m_fscHz, m_crystal, m_latency})
        connect(s, &QSpinBox::valueChanged, this, &MainWindow::onParamChanged);
    connect(m_sixdb, &QCheckBox::toggled, this, &MainWindow::onParamChanged);

    connect(m_apply, &QPushButton::clicked, this, &MainWindow::applyAll);
    connect(reread, &QPushButton::clicked, this, &MainWindow::loadFromCard);
    connect(defaults, &QPushButton::clicked, this, [this] {
        setUiFromValues(kDefaults);
        if (m_autoApply->isChecked()) applyAll();
    });
    connect(save, &QPushButton::clicked, this, &MainWindow::savePersistent);
    connect(unsave, &QPushButton::clicked, this, &MainWindow::removePersistent);
    connect(m_reload, &QPushButton::clicked, this, [this] {
        stopReader();
        QProcess p;
        p.start("pkexec", {"/bin/sh", "-c", "modprobe -r cxadc && modprobe cxadc && sleep 1"});
        p.waitForFinished(-1);
        log(p.exitCode() == 0 ? "cxadc module reloaded." : "Failed to reload module: " +
                                                                 QString::fromLocal8Bit(p.readAllStandardError()));
        refreshCards();
    });
    connect(m_drvActive, &QComboBox::activated, this, &MainWindow::switchDriver);
    connect(m_drvBoot, &QComboBox::activated, this, &MainWindow::setBootDriver);
    connect(m_cx88Fmt, &QComboBox::activated, this, [this] {
        QSettings("cxadc-gui", "cxadc-gui").setValue("cx88/lines", m_cx88Fmt->currentData().toInt());
        applyCx88Format();
    });
    connect(m_autoLevelBtn, &QPushButton::clicked, this, &MainWindow::runAutoLevel);
    connect(m_monBtn, &QPushButton::clicked, this, &MainWindow::toggleMonitor);
    connect(m_recBtn, &QPushButton::clicked, this, &MainWindow::toggleRecord);
    connect(m_pvPal, &QPushButton::clicked, this, [this] { previewVideo(true); });
    connect(m_pvNtsc, &QPushButton::clicked, this, [this] { previewVideo(false); });
    connect(browse, &QPushButton::clicked, this, [this] {
        QString f = QFileDialog::getSaveFileName(this, "Save capture", m_outFile->text(),
                                                 "Raw samples (*.u8 *.u16 *.raw);;All files (*)");
        if (!f.isEmpty()) m_outFile->setText(f);
    });

    m_fscMHz->setVisible(false);
    m_fscHz->setVisible(false);
    refreshDriverState();
    refreshCards();
    if (boundDriver().contains("cx88"))
        applyCx88Format();
}

MainWindow::~MainWindow()
{
    stopReader();
    if (m_autoLevel) m_autoLevel->wait();
    if (m_ffplay) m_ffplay->kill();
}

QString MainWindow::card() const { return m_card->currentData().toString(); }

void MainWindow::log(const QString &s)
{
    m_log->appendPlainText(QDateTime::currentDateTime().toString("HH:mm:ss  ") + s);
}

void MainWindow::refreshCards()
{
    QString prev = card();
    QSignalBlocker b(m_card);
    m_card->clear();
    for (const QString &c : Sysfs::listCards())
        m_card->addItem(QString("%1  (/dev/%1)").arg(c), c);
    int idx = m_card->findData(prev);
    if (idx >= 0) m_card->setCurrentIndex(idx);
    const bool any = m_card->count() > 0;
    setControlsBusy(false);
    if (!any) {
        m_perm->setText("<span style='color:#d33'>No cxadc card found. "
                        "Select the cxadc driver above.</span>");
        log("No card found in /sys/class/cxadc");
        return;
    }
    updatePermLabel();
    loadFromCard();
}

void MainWindow::updatePermLabel()
{
    if (card().isEmpty()) return;
    if (Sysfs::canWrite(card())) {
        m_perm->setText("<span style='color:#2a2'>✔ Parameters are writable</span>");
        m_autoApply->setEnabled(true);
    } else {
        m_perm->setText("<span style='color:#c80'>⚠ No write permission in /sys: every "
                        "change asks for a password (pkexec). Run install-cxadc.sh and "
                        "make sure you are in the 'video' group.</span>");
        m_autoApply->setChecked(false);
        m_autoApply->setEnabled(false);
    }
}

void MainWindow::loadFromCard()
{
    if (card().isEmpty()) return;
    QMap<QString, int> v;
    for (const QString &n : Sysfs::paramNames()) {
        int x;
        if (Sysfs::readParam(card(), n, x)) v[n] = x;
        else log("Could not read " + n);
    }
    setUiFromValues(v);
    QStringList parts;
    for (auto it = v.begin(); it != v.end(); ++it) parts << QString("%1=%2").arg(it.key()).arg(it.value());
    log(card() + ": " + parts.join(" "));
}

void MainWindow::setUiFromValues(const QMap<QString, int> &v)
{
    m_loading = true;
    auto setCombo = [](QComboBox *c, int val) { int i = c->findData(val); if (i >= 0) c->setCurrentIndex(i); };
    if (v.contains("vmux")) setCombo(m_vmux, v["vmux"] & 3);
    if (v.contains("audsel")) setCombo(m_audsel, v["audsel"] < 0 ? -1 : (v["audsel"] & 3));
    if (v.contains("level")) m_level->setValue(v["level"]);
    if (v.contains("sixdb")) m_sixdb->setChecked(v["sixdb"] != 0);
    if (v.contains("center_offset")) m_offset->setValue(v["center_offset"]);
    if (v.contains("tenbit")) setCombo(m_tenbit, v["tenbit"] ? 1 : 0);
    if (v.contains("crystal")) m_crystal->setValue(v["crystal"]);
    if (v.contains("latency")) m_latency->setValue(v["latency"]);
    if (v.contains("tenxfsc")) {
        int t = v["tenxfsc"];
        if (t >= 0 && t <= 2) setCombo(m_fscMode, t);
        else if (t >= 10 && t <= 99) { setCombo(m_fscMode, 10); m_fscMHz->setValue(t); }
        else if (t >= 100) { setCombo(m_fscMode, 100); m_fscHz->setValue(t); }
        else setCombo(m_fscMode, 0);
    }
    m_loading = false;
    updateRateLabel();
}

QMap<QString, int> MainWindow::currentValues() const
{
    QMap<QString, int> v;
    v["vmux"] = m_vmux->currentData().toInt();
    v["audsel"] = m_audsel->currentData().toInt();
    v["level"] = m_level->value();
    v["sixdb"] = m_sixdb->isChecked() ? 1 : 0;
    v["center_offset"] = m_offset->value();
    v["tenbit"] = m_tenbit->currentData().toInt();
    v["crystal"] = m_crystal->value();
    v["latency"] = m_latency->value();
    const int mode = m_fscMode->currentData().toInt();
    v["tenxfsc"] = mode == 10 ? m_fscMHz->value() : mode == 100 ? m_fscHz->value() : mode;
    return v;
}

void MainWindow::updateRateLabel()
{
    const double c = m_crystal->value();
    const int mode = m_fscMode->currentData().toInt();
    double f;
    QString note;
    if (mode == 0) f = c;
    else if (mode == 1) f = c * 1.25;
    else if (mode == 2) f = c * (40000000.0 / 28636363.0);
    else {
        f = mode == 10 ? m_fscMHz->value() * 1e6 : double(m_fscHz->value());
        const double lo = c / 40 * 14, hi = c / 40 * 50;
        if (f < lo) { f = lo; note = " (clamped to minimum)"; }
        if (f > hi) { f = hi; note = " (clamped to maximum)"; }
    }
    const bool sixteen = m_tenbit->currentData().toInt() == 1;
    const double out = sixteen ? f / 2 : f;
    m_rate->setText(QString("%1 MSPS %2  —  %3 MB/s%4")
                        .arg(out / 1e6, 0, 'f', 3)
                        .arg(sixteen ? "16-bit" : "8-bit")
                        .arg(f / 1e6, 0, 'f', 1)
                        .arg(note));
}

bool MainWindow::writeValues(const QMap<QString, int> &v)
{
    if (card().isEmpty()) return false;
    QMap<QString, int> denied;
    for (auto it = v.begin(); it != v.end(); ++it) {
        int e = Sysfs::writeParam(card(), it.key(), it.value());
        if (e == EACCES || e == EPERM) denied[it.key()] = it.value();
        else if (e) log(QString("Error writing %1: %2").arg(it.key(), strerror(e)));
    }
    if (!denied.isEmpty()) {
        QString err;
        if (!Sysfs::writeParamsPrivileged(card(), denied, &err)) {
            log("Failed to apply as root: " + err);
            return false;
        }
    }
    return true;
}

void MainWindow::onParamChanged()
{
    updateRateLabel();
    if (m_loading || !m_autoApply->isChecked() || m_recording) return;
    if (writeValues(currentValues()) && m_reader) m_restartTimer->start();
}

void MainWindow::applyAll()
{
    if (writeValues(currentValues())) {
        log("Parameters applied to " + card());
        if (m_reader && !m_recording) m_restartTimer->start();
    }
}

void MainWindow::stopReader()
{
    m_restartTimer->stop();
    if (!m_reader) return;
    AdcReader *r = m_reader;
    m_reader = nullptr;
    disconnect(r, nullptr, this, nullptr);
    r->stop();
    if (!r->wait(3000)) {
        log("Reader did not respond; it will be stopped in the background.");
        connect(r, &QThread::finished, r, &QObject::deleteLater);
    } else {
        delete r;
    }
    m_recording = false;
    m_monBtn->setText("▶ Start monitor");
    m_recBtn->setText("● Record");
    setControlsBusy(false);
}

void MainWindow::startReader(const QString &outFile, double maxSec)
{
    if (card().isEmpty()) return;
    const bool sixteen = m_tenbit->currentData().toInt() == 1;
    auto *r = new AdcReader("/dev/" + card(), sixteen, outFile, maxSec);
    m_reader = r;
    m_recording = !outFile.isEmpty();
    connect(r, &AdcReader::stats, this, &MainWindow::onStats, Qt::QueuedConnection);
    connect(r, &AdcReader::failed, this, [this](const QString &m) {
        log(m);
        QMessageBox::warning(this, "CXADC", m);
    });
    connect(r, &QThread::finished, this, [this, r] {
        if (m_reader != r) return;
        if (m_recording) log(QString("Recording finished: %1").arg(m_outFile->text()));
        stopReader();
    });
    m_monBtn->setText(m_recording ? "▶ Start monitor" : "■ Stop monitor");
    m_recBtn->setText(m_recording ? "■ Stop recording" : "● Record");
    setControlsBusy(m_recording);
    r->start(QThread::HighPriority);
}

void MainWindow::setControlsBusy(bool busy)
{
    // Parameters are locked while recording / auto-adjusting
    const bool hasCard = m_card->count() > 0;
    for (QWidget *w : std::initializer_list<QWidget *>{
             m_vmux, m_audsel, m_tenbit, m_fscMode, m_levelSl, m_offsetSl, m_level, m_offset, m_fscMHz,
             m_fscHz, m_crystal, m_crystalPreset, m_latency, m_sixdb, m_apply, m_reload, m_autoLevelBtn,
             m_card, m_pvPal, m_pvNtsc})
        w->setEnabled(!busy && (w == m_card || hasCard));
    m_monBtn->setEnabled(!busy && hasCard);
    m_recBtn->setEnabled(hasCard);
}

void MainWindow::toggleMonitor()
{
    if (m_reader) { stopReader(); m_statLbl->setText("Monitor stopped."); return; }
    if (m_ffplay) { m_ffplay->kill(); m_ffplay->waitForFinished(2000); }
    startReader(QString(), 0);
}

void MainWindow::toggleRecord()
{
    if (m_recording) { stopReader(); log("Recording stopped."); return; }
    const QString f = m_outFile->text().trimmed();
    if (f.isEmpty()) return;
    if (QFile::exists(f) &&
        QMessageBox::question(this, "Overwrite?", f + " already exists. Overwrite it?") != QMessageBox::Yes)
        return;
    stopReader();
    if (m_ffplay) { m_ffplay->kill(); m_ffplay->waitForFinished(2000); }
    log("Recording to " + f);
    startReader(f, m_recSecs->value());
}

void MainWindow::onStats(const AdcStats &s)
{
    const int fs = s.sixteen ? 65535 : 255;
    const double dc = (s.mean - fs / 2.0) / fs * 100.0;
    const double use = double(s.max - s.min) / fs * 100.0;
    auto clipColor = [](qint64 n) { return n ? "#e44" : "#4c4"; };
    QString t = QString("min <b>%1</b> (%2%)&nbsp;&nbsp; max <b>%3</b> (%4%)&nbsp;&nbsp; range used <b>%5%</b><br>"
                        "DC offset <b>%6%</b>&nbsp;&nbsp; clip low <b style='color:%7'>%8</b>&nbsp;&nbsp; "
                        "clip high <b style='color:%9'>%10</b><br>"
                        "measured rate <b>%11 MSPS</b>&nbsp;&nbsp; samples %12")
                    .arg(s.min).arg(s.min * 100.0 / fs, 0, 'f', 1)
                    .arg(s.max).arg(s.max * 100.0 / fs, 0, 'f', 1)
                    .arg(use, 0, 'f', 1)
                    .arg(dc, 0, 'f', 2)
                    .arg(clipColor(s.clipLow)).arg(s.clipLow)
                    .arg(clipColor(s.clipHigh)).arg(s.clipHigh)
                    .arg(s.msps, 0, 'f', 2)
                    .arg(s.nsamp);
    m_statLbl->setText(t);
    m_hist->setData(s.hist);
    m_wave->setData(s.wave, fs);
    if (m_recording)
        m_recLbl->setText(QString("Recording: %1 s — %2 MB")
                              .arg(s.elapsed, 0, 'f', 1)
                              .arg(s.totalBytes / 1e6, 0, 'f', 1));
}

void MainWindow::runAutoLevel()
{
    if (!Sysfs::canWrite(card())) {
        QMessageBox::warning(this, "CXADC", "Automatic gain adjustment needs write permission in /sys "
                                            "(install the udev rules with install-cxadc.sh).");
        return;
    }
    const bool wasMonitoring = m_reader != nullptr;
    stopReader();
    setControlsBusy(true);
    log("Automatic gain adjustment started (connect a live signal)…");
    auto *a = new AutoLevel(card(), m_tenbit->currentData().toInt() == 1);
    m_autoLevel = a;
    connect(a, &AutoLevel::progress, this, &MainWindow::log);
    connect(a, &AutoLevel::failed, this, [this](const QString &m) { log(m); QMessageBox::warning(this, "CXADC", m); });
    connect(a, &QThread::finished, this, [this, a, wasMonitoring] {
        setControlsBusy(false);
        if (a->result() >= 0) {
            m_loading = true;
            m_level->setValue(a->result());
            m_loading = false;
        }
        a->deleteLater();
        if (wasMonitoring) startReader(QString(), 0);
    });
    a->start();
}

void MainWindow::savePersistent()
{
    QString err;
    if (Sysfs::savePersistent(card(), currentValues(), &err))
        log("Boot defaults saved to " + Sysfs::persistRulesPath());
    else
        log("Failed to save boot default: " + err);
}

void MainWindow::removePersistent()
{
    QString err;
    if (Sysfs::removePersistent(card(), &err))
        log("Boot default removed for " + card());
    else
        log("Failed: " + err);
}

void MainWindow::previewVideo(bool pal)
{
    if (QStandardPaths::findExecutable("ffplay").isEmpty()) {
        QMessageBox::warning(this, "CXADC", "ffplay not found. Install it with: sudo pacman -S ffmpeg");
        return;
    }
    stopReader();
    if (m_ffplay) { m_ffplay->kill(); m_ffplay->waitForFinished(2000); }
    const bool sixteen = m_tenbit->currentData().toInt() == 1;
    QStringList args = {"-hide_banner", "-async", "1", "-f", "rawvideo", "-pixel_format",
                        sixteen ? "gray16le" : "gray8", "-video_size",
                        pal ? (sixteen ? "916x625" : "1832x625") : (sixteen ? "910x525" : "1820x525"),
                        "-window_title", QString("cxadc %1 — %2").arg(card(), pal ? "PAL" : "NTSC"),
                        "-i", "/dev/" + card(), "-vf",
                        pal ? "scale=1135x625,eq=gamma=0.5:contrast=1.5" : "scale=910x525,eq=gamma=0.5:contrast=1.5"};
    m_ffplay = new QProcess(this);
    connect(m_ffplay, &QProcess::finished, m_ffplay, &QObject::deleteLater);
    m_ffplay->start("ffplay", args);
    log("ffplay " + args.join(' '));
}

// ---------- Driver switching ----------

// Finds which driver is bound to the CX2388x cards (video function, 14f1:8800)
static QString boundDriver()
{
    QDir d("/sys/bus/pci/devices");
    QStringList drivers;
    for (const QString &dev : d.entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::System)) {
        auto rd = [&](const char *f) {
            QFile x(d.filePath(dev) + "/" + f);
            return x.open(QIODevice::ReadOnly) ? QString::fromLatin1(x.readAll()).trimmed() : QString();
        };
        if (rd("vendor") != "0x14f1" || rd("device") != "0x8800") continue;
        const QString link = QFile::symLinkTarget(d.filePath(dev) + "/driver");
        drivers << (link.isEmpty() ? QString("none") : QFileInfo(link).fileName());
    }
    drivers.removeDuplicates();
    return drivers.join(", ");
}

static QString bootDriver()
{
    QFile f("/etc/modprobe.d/cxadc.conf");
    if (!f.open(QIODevice::ReadOnly)) return "cx88";
    const QString s = QString::fromUtf8(f.readAll());
    return s.contains(QRegularExpression("^\\s*blacklist\\s+cx8800", QRegularExpression::MultilineOption))
               ? "cxadc" : "cx88";
}

// The cx88 driver keeps one capture format per card, shared by every program that opens
// /dev/videoN. Set it to the full interlaced frame so apps that don't pick a format
// themselves get both fields: 720x525 on 525-line standards with the patched driver from
// cx88-fullraster/ (the stock driver clamps this to 720x480), 720x576 on 625-line ones.
static QStringList setCx88FullFrame(int lines525)
{
    QStringList out;
    QDir d("/sys/class/video4linux");
    for (const QString &v : d.entryList({"video*"}, QDir::AllEntries | QDir::System)) {
        const QString drv = QFileInfo(QFile::symLinkTarget(d.filePath(v) + "/device/driver")).fileName();
        if (drv != "cx8800") continue;
        QFile nameF(d.filePath(v) + "/name");
        const QString name = nameF.open(QIODevice::ReadOnly) ? QString::fromUtf8(nameF.readAll()).trimmed() : QString();
        if (!name.contains(" video")) continue;   // skip the vbi and radio nodes

        const QString dev = "/dev/" + v;
        int fd = ::open(dev.toLocal8Bit().constData(), O_RDWR | O_NONBLOCK);
        for (int i = 0; fd < 0 && errno == ENOENT && i < 20; ++i) {  // udev may still be creating it
            ::usleep(100000);
            fd = ::open(dev.toLocal8Bit().constData(), O_RDWR | O_NONBLOCK);
        }
        if (fd < 0) { out << QString("%1: could not open (%2)").arg(dev, strerror(errno)); continue; }

        v4l2_std_id std = V4L2_STD_NTSC_M;
        ioctl(fd, VIDIOC_G_STD, &std);
        const unsigned int lines = (std & V4L2_STD_525_60) ? lines525 : 576;

        v4l2_format fmt{};
        fmt.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        if (ioctl(fd, VIDIOC_G_FMT, &fmt) == 0) {
            fmt.fmt.pix.width = 720;
            fmt.fmt.pix.height = lines;
            fmt.fmt.pix.field = V4L2_FIELD_INTERLACED;
            fmt.fmt.pix.bytesperline = 0;
            fmt.fmt.pix.sizeimage = 0;
            if (ioctl(fd, VIDIOC_S_FMT, &fmt) == 0)
                out << QString("%1: %2x%3 %4").arg(dev).arg(fmt.fmt.pix.width).arg(fmt.fmt.pix.height)
                           .arg(fmt.fmt.pix.field == V4L2_FIELD_INTERLACED ? "interlaced" : "NOT interlaced");
            else
                out << QString("%1: could not set the format (%2)").arg(dev, strerror(errno));
        }
        ::close(fd);
    }
    return out;
}

void MainWindow::applyCx88Format()
{
    const int want = m_cx88Fmt->currentData().toInt();
    for (const QString &l : setCx88FullFrame(want)) {
        log("cx88 capture format → " + l);
        if (!l.contains(QString("x%1 ").arg(want)) && l.contains("x480 "))
            log("  (the stock cx88 driver is limited to 480 lines: install cx88-fullraster/ for 486/525)");
    }
}

void MainWindow::refreshDriverState()
{
    const QString bound = boundDriver();
    QSignalBlocker b1(m_drvActive), b2(m_drvBoot);
    if (bound.contains("cxadc")) m_drvActive->setCurrentIndex(m_drvActive->findData("cxadc"));
    else if (bound.contains("cx88")) m_drvActive->setCurrentIndex(m_drvActive->findData("cx88"));
    m_drvBoot->setCurrentIndex(m_drvBoot->findData(bootDriver()));
    QString extra;
    if (bound.contains("cx88")) {
        QStringList v = QDir("/dev").entryList({"video*"}, QDir::System);
        extra = v.isEmpty() ? QString() : " — devices: " + v.join(", ");
    }
    m_drvStatus->setText(QString("<span style='color:gray'>Currently bound to the card: <b>%1</b>%2</span>")
                             .arg(bound.isEmpty() ? "card not found" : bound, extra));
}

void MainWindow::switchDriver()
{
    const QString want = m_drvActive->currentData().toString();
    const QString bound = boundDriver();
    if ((want == "cxadc" && bound.contains("cxadc")) || (want == "cx88" && bound.contains("cx88"))) return;

    stopReader();
    if (m_ffplay) { m_ffplay->kill(); m_ffplay->waitForFinished(2000); }

    const QString unloadCx88 =
        "for m in cx88_blackbird cx88_dvb cx8802 cx88_alsa cx8800 cx88xx; do "
        "if [ -d /sys/module/$m ]; then modprobe -r $m || exit 1; fi; done";
    const QString script = want == "cxadc"
        ? unloadCx88 + "; modprobe cxadc && sleep 1"
        : "if [ -d /sys/module/cxadc ]; then modprobe -r cxadc || exit 1; fi; "
          "modprobe cx8800 && modprobe -q cx88_alsa; sleep 1; true";

    log(QString("Switching driver to %1…").arg(want));
    setEnabled(false);
    QProcess p;
    p.start("pkexec", {"/bin/sh", "-c", script});
    p.waitForFinished(-1);
    setEnabled(true);
    if (p.exitCode() != 0) {
        const QString err = QString::fromLocal8Bit(p.readAllStandardError()).trimmed();
        log("Failed to switch driver: " + (err.isEmpty() ? "cancelled or module in use" : err));
        QMessageBox::warning(this, "CXADC", "Could not switch the driver.\n"
                             "Close any program using the card (e.g. /dev/video*) and try again.\n\n" + err);
    } else {
        log("Active driver: " + boundDriver());
        if (want == "cx88")
            applyCx88Format();
    }
    refreshDriverState();
    refreshCards();
}

void MainWindow::setBootDriver()
{
    const QString want = m_drvBoot->currentData().toString();
    if (want == bootDriver()) return;
    const QString conf = want == "cxadc"
        ? "# blacklist cx88 modules\nblacklist cx88_alsa\nblacklist cx8800\nblacklist cx88xx\n"
          "blacklist cx8802\nblacklist cx88_blackbird\nblacklist cx2341x\n"
        : "# cx88 at boot (set by cxadc-gui); cxadc is only loaded manually\nblacklist cxadc\n";
    QProcess p;
    p.start("pkexec", {"/bin/sh", "-c", QString("printf '%1' > /etc/modprobe.d/cxadc.conf").arg(conf)});
    p.waitForFinished(-1);
    if (p.exitCode() == 0) log("Driver at boot: " + want);
    else log("Failed to change the boot driver");
    refreshDriverState();
}
