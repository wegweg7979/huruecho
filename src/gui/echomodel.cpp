#include "echomodel.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcessEnvironment>
#include <QStandardPaths>
#include <QSet>

#include <cmath>

namespace {

QString resolveSharedPath()
{
    char buf[512];
    if (he_shared_default_path(buf, sizeof(buf)) != 0) return {};
    return QString::fromLocal8Bit(buf);
}

} // namespace

EchoModel::EchoModel(const QString &ctlPath, QObject *parent)
    : QObject(parent)
{
    he_preset_default(&m_p);
    const QByteArray envCtl = qgetenv("HURUECHO_CTL");
    if (!ctlPath.isEmpty()) m_ctlPath = ctlPath;
    else if (!envCtl.isEmpty()) m_ctlPath = QString::fromLocal8Bit(envCtl);
    else m_ctlPath = QStringLiteral("huruecho-ctl");
    // Rack tools (tests may override both).
    {
        const QString rackBinDir = qEnvironmentVariable("HURUECHO_RACK_BIN");
        m_rackBinPath = rackBinDir.isEmpty() ? QStringLiteral("hururack") : rackBinDir;
        const QString rackCtlDir = qEnvironmentVariable("HURUECHO_RACK_CTL");
        m_rackCtlPath = rackCtlDir.isEmpty() ? QStringLiteral("hururack-ctl") : rackCtlDir;
    }

    const QByteArray stateEnv = qgetenv("XDG_STATE_HOME");
    m_stateDir = (stateEnv.isEmpty() ? QDir::homePath() + "/.local/state"
                                     : QString::fromLocal8Bit(stateEnv)) + "/huruecho";

    scanPresets();
    loadLast();

    m_sharedPath = resolveSharedPath();
    if (!m_sharedPath.isEmpty()) {
        m_shared = he_shared_open(m_sharedPath.toLocal8Bit().constData(), 1);
        if (m_shared) {
            he_shared_write_params(m_shared, &m_p);
            m_shared->fs = 48000;
        }
    }

    m_meterPoll.setInterval(33);
    connect(&m_meterPoll, &QTimer::timeout, this, &EchoModel::pollMeters);
    m_meterPoll.start();

    m_chainPoll.setInterval(3000);
    connect(&m_chainPoll, &QTimer::timeout, this, &EchoModel::refreshChain);
    m_chainPoll.start();
    QTimer::singleShot(0, this, &EchoModel::refreshChain);
    refreshDevices();
}

EchoModel::~EchoModel()
{
    if (m_devProc) { m_devProc->disconnect(this); m_devProc->kill(); m_devProc->waitForFinished(200); }
    if (m_ctlProc) { m_ctlProc->kill(); m_ctlProc->waitForFinished(200); }
    if (m_probeProc) { m_probeProc->disconnect(this); m_probeProc->kill(); m_probeProc->waitForFinished(200); }
    if (m_shared) he_shared_close(m_shared);
}

QString EchoModel::modeName() const { return QString::fromUtf8(he_mode_name(m_p.mode)); }

QVariantList EchoModel::headsActive() const
{
    int heads[HE_HEADS] = {0, 0, 0};
    he_mode_heads(m_p.mode, heads);
    QVariantList out;
    for (int h = 0; h < HE_HEADS; ++h) out.append(heads[h]);
    return out;
}

bool EchoModel::reverbActive() const
{
    return he_mode_heads(m_p.mode, nullptr) != 0;
}

QVariantList EchoModel::spectrum() const
{
    if (!m_demoSpectrum.isEmpty()) return m_demoSpectrum;
    QVariantList out;
    if (!m_shared) return out;
    out.reserve(HE_BINS);
    for (int b = 0; b < HE_BINS; ++b) out.append(double(m_shared->out_bins_db[b]));
    return out;
}

void EchoModel::setRawPreset(const HePreset &p)
{
    m_p = p;
    he_preset_clamp(&m_p);
    m_demoSpectrum.clear();
    commit();
}

void EchoModel::setStatus(const QString &s)
{
    if (m_status == s) return;
    m_status = s;
    emit statusChanged();
}

void EchoModel::pushUndo()
{
    m_undo.append(m_p);
    if (m_undo.size() > 128) m_undo.removeFirst();
    m_redo.clear();
    emit historyChanged();
}

void EchoModel::commit()
{
    he_preset_clamp(&m_p);
    if (m_shared) he_shared_write_params(m_shared, &m_p);
    saveLast();
    if (!m_presetName.isEmpty()) m_presetName.clear();
    emit changed();
    emit presetChanged();
}

void EchoModel::setParam(const QString &key, double value)
{
    if (key == QLatin1String("mode")) { pushUndo(); m_p.mode = qBound(1, int(value), HE_MODES); }
    else if (key == QLatin1String("repeatRate") || key == QLatin1String("repeat_rate")) { pushUndo(); m_p.repeat_rate = float(value); }
    else if (key == QLatin1String("intensity")) { pushUndo(); m_p.intensity = float(value); }
    else if (key == QLatin1String("bass")) { pushUndo(); m_p.bass = float(value); }
    else if (key == QLatin1String("treble")) { pushUndo(); m_p.treble = float(value); }
    else if (key == QLatin1String("echoVol") || key == QLatin1String("echo_vol")) { pushUndo(); m_p.echo_vol = float(value); }
    else if (key == QLatin1String("reverbVol") || key == QLatin1String("reverb_vol")) { pushUndo(); m_p.reverb_vol = float(value); }
    else if (key == QLatin1String("wow")) { pushUndo(); m_p.wow = float(value); }
    else if (key == QLatin1String("drive")) { pushUndo(); m_p.drive = float(value); }
    else if (key == QLatin1String("input") || key == QLatin1String("inputDb")) { pushUndo(); m_p.input_db = float(value); }
    else if (key == QLatin1String("output") || key == QLatin1String("outputDb")) { pushUndo(); m_p.output_db = float(value); }
    else return;
    commit();
}

void EchoModel::setMode(int value)
{
    pushUndo();
    m_p.mode = qBound(1, value, HE_MODES);
    commit();
}

void EchoModel::undo()
{
    if (m_undo.isEmpty()) return;
    m_redo.append(m_p);
    m_p = m_undo.takeLast();
    he_preset_clamp(&m_p);
    if (m_shared) he_shared_write_params(m_shared, &m_p);
    saveLast();
    m_presetName.clear();
    emit historyChanged();
    emit changed();
    emit presetChanged();
}

void EchoModel::redo()
{
    if (m_redo.isEmpty()) return;
    m_undo.append(m_p);
    m_p = m_redo.takeLast();
    he_preset_clamp(&m_p);
    if (m_shared) he_shared_write_params(m_shared, &m_p);
    saveLast();
    m_presetName.clear();
    emit historyChanged();
    emit changed();
    emit presetChanged();
}

void EchoModel::scanPresets()
{
    QSet<QString> names;
    const QString appDir = QStandardPaths::writableLocation(QStandardPaths::ConfigLocation)
                           + QStringLiteral("/huruecho/presets");
    const QStringList dirs = { QStringLiteral("presets"), appDir };
    for (const QString &d : dirs) {
        const QDir dir(d);
        for (const QString &f : dir.entryList({QStringLiteral("*.echo")}, QDir::Files)) {
            const QFileInfo fi(f);
            if (fi.completeBaseName() != QLatin1String("last"))
                names.insert(fi.completeBaseName());
        }
    }
    m_presets = names.values();
    m_presets.sort();
    emit presetsChanged();
}

void EchoModel::loadPreset(const QString &nameOrPath)
{
    QString path;
    if (nameOrPath.contains('/')) path = nameOrPath;
    else {
        const QString appDir = QStandardPaths::writableLocation(QStandardPaths::ConfigLocation)
                               + QStringLiteral("/huruecho/presets");
        for (const QString &d : { QStringLiteral("presets"), appDir }) {
            const QString cand = d + '/' + nameOrPath + QStringLiteral(".echo");
            if (QFile::exists(cand)) { path = cand; break; }
        }
    }
    if (path.isEmpty() || !QFile::exists(path)) {
        setStatus(QStringLiteral("preset '%1' not found").arg(nameOrPath));
        return;
    }
    HePreset np;
    char err[256] = "";
    if (he_preset_parse_file(path.toLocal8Bit().constData(), &np, err, sizeof(err)) != 0) {
        setStatus(QStringLiteral("preset: %1").arg(QString::fromLocal8Bit(err)));
        return;
    }
    pushUndo();
    m_p = np;
    m_demoSpectrum.clear();
    m_presetName = nameOrPath.contains('/') ? QFileInfo(nameOrPath).completeBaseName() : nameOrPath;
    if (m_shared) he_shared_write_params(m_shared, &m_p);
    saveLast();
    setStatus(QStringLiteral("preset '%1'").arg(m_presetName));
    emit changed();
    emit presetChanged();
}

void EchoModel::reset()
{
    pushUndo();
    he_preset_default(&m_p);
    m_demoSpectrum.clear();
    m_presetName.clear();
    commit();
}

void EchoModel::saveLast() const
{
    QDir().mkpath(m_stateDir);
    he_preset_save_file((m_stateDir + QStringLiteral("/last.echo")).toLocal8Bit().constData(), &m_p);
}

void EchoModel::loadLast()
{
    const QString path = m_stateDir + QStringLiteral("/last.echo");
    if (!QFile::exists(path)) return;
    HePreset np;
    char err[256] = "";
    if (he_preset_parse_file(path.toLocal8Bit().constData(), &np, err, sizeof(err)) == 0)
        m_p = np;
}

void EchoModel::pollMeters()
{
    if (!m_demoSpectrum.isEmpty()) return;
    if (!m_shared) return;
    m_levelIn = m_shared->in_level_db;
    m_levelOut = m_shared->out_level_db;
    m_running = m_shared->running != 0;
    emit metersChanged();
}

void EchoModel::demoSeed()
{
    HePreset p;
    he_preset_default(&p);
    p.mode = 11;
    p.repeat_rate = 0.45f;
    p.intensity = 0.6f;
    p.bass = 0.55f;
    p.treble = 0.6f;
    p.echo_vol = 0.55f;
    p.reverb_vol = 0.4f;
    p.wow = 0.5f;
    p.drive = 0.45f;
    m_p = p;
    m_presetName = QStringLiteral("psych");
    m_demoSpectrum.clear();
    for (int b = 0; b < HE_BINS; ++b) {
        const double x = double(b) / double(HE_BINS - 1);
        // decaying echo spectrum: strong low/mid body, falling tail with
        // a couple of tape-echo comb ripples
        m_demoSpectrum.append(-18.0 - 42.0 * x * x - 10.0 * x
                              - 6.0 * std::sin(x * 31.0)
                              + 9.0 * std::exp(-std::pow((x - 0.28) / 0.09, 2.0))
                              + 5.0 * std::exp(-std::pow((x - 0.55) / 0.07, 2.0)));
    }
    m_levelIn = -14.2;
    m_levelOut = -16.8;
    m_running = true;
    m_demo = true;
    emit changed();
    emit presetChanged();
    emit metersChanged();
    seedDemoDevices();
}

// ---- chain control (huruecho-ctl asynchronously, like the other windows) ----

void EchoModel::refreshChain()
{
    if (m_chainBusy || m_probeProc) return;
    // Rack membership first, so the pickers can lock while this echo is a
    // hururack slot. rc 0 with a slot number = racked; anything else (label
    // absent, hururack not installed) = standalone. The status read below
    // then follows the matching ctl, exactly as the toggles do.
    auto *probe = new QProcess(this);
    m_probeProc = probe;
    connect(probe, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
            [this, probe](int rc, QProcess::ExitStatus status) {
                bool racked = false;
                int slot = -1;
                if (status == QProcess::NormalExit && rc == 0) {
                    bool ok = false;
                    const int v = QString::fromLocal8Bit(probe->readAllStandardOutput()).trimmed().toInt(&ok);
                    if (ok && v >= 0) { racked = true; slot = v; }
                }
                if (m_probeProc == probe) m_probeProc = nullptr;
                probe->deleteLater();
                if (racked != m_racked || slot != m_rackSlot) {
                    m_racked = racked;
                    m_rackSlot = slot;
                    emit chainChanged();
                }
                refreshChainStatus();
            });
    connect(probe, &QProcess::errorOccurred, this, [this, probe](QProcess::ProcessError) {
        if (m_probeProc == probe) m_probeProc = nullptr;
        probe->deleteLater();
        const bool was = m_racked;
        m_racked = false;
        m_rackSlot = -1;
        if (was) emit chainChanged();
        refreshChainStatus();
    });
    probe->start(m_rackBinPath, {QStringLiteral("--slot-of"), QStringLiteral("huruecho_tape_echo")});
}

QString EchoModel::activeCtlPath() const
{
    return m_racked ? m_rackCtlPath : m_ctlPath;
}

void EchoModel::refreshChainStatus()
{
    if (m_chainBusy) return;
    auto *proc = new QProcess(this);
    proc->start(activeCtlPath(), {QStringLiteral("status")});
    connect(proc, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
            [this, proc](int, QProcess::ExitStatus) {
                const QString out = QString::fromLocal8Bit(proc->readAllStandardOutput());
                bool on = false;
                bool byp = false;
                QString inp;
                QString tgt;
                for (const QString &line : out.split('\n')) {
                    if (line.startsWith(QLatin1String("conf:")) &&
                        !line.contains(QLatin1String("(none)")))
                        on = true;
                    if (line.startsWith(QLatin1String("bypassed:")))
                        byp = line.contains(QLatin1String("yes"));
                    if (line.startsWith(QLatin1String("input:")))
                        inp = line.mid(6).trimmed();
                    if (line.startsWith(QLatin1String("target:")))
                        tgt = line.mid(7).trimmed();
                }
                if (on != m_chainOn) {
                    m_chainOn = on;
                    emit chainChanged();
                }
                if (m_chainBypassed != byp) { m_chainBypassed = byp; emit chainChanged(); }
                bool devChanged = false;
                if (!inp.isEmpty() && inp != QStringLiteral("(unset)") && m_inputRaw != inp) { m_inputRaw = inp; devChanged = true; }
                if (m_outputRaw != tgt) { m_outputRaw = tgt; devChanged = true; }
                if (devChanged) emit devicesChanged();

                proc->deleteLater();
            });
    connect(proc, &QProcess::errorOccurred, this, [proc]() { proc->deleteLater(); });
}


// Generic ctl action (bypass/use/input/output): same async pattern and
// status reporting as toggleChain, with the action's arguments appended.
void EchoModel::runCtlAction(const QString &action, const QStringList &args, const QString &busyText)
{
    if (m_chainBusy) return;
    const QString prog = activeCtlPath();
    m_chainBusy = true;
    emit chainChanged();
    setStatus(busyText);
    QProcess *p = new QProcess(this);
    m_ctlProc = p;
    connect(p, &QProcess::errorOccurred, this, [this, p](QProcess::ProcessError) {
        if (m_ctlProc == p) m_ctlProc = nullptr;
        m_chainBusy = false;
        emit chainChanged();
        setStatus(QStringLiteral("%1 is not available (install it with 'make install')").arg(p->program()));
        p->deleteLater();
    });
    connect(p, qOverload<int, QProcess::ExitStatus>(&QProcess::finished),
            this, [this, p, action](int rc, QProcess::ExitStatus) {
        const QString out = QString::fromLocal8Bit(p->readAllStandardOutput());
        const QString err = QString::fromLocal8Bit(p->readAllStandardError()).trimmed();
        const QStringList lines = out.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        const QString last = lines.isEmpty() ? QString() : lines.last().trimmed();
        if (m_ctlProc != p) { p->deleteLater(); return; }
        m_ctlProc = nullptr;
        m_chainBusy = false;
        if (rc == 0 && action == QLatin1String("bypass")) m_chainBypassed = true;
        else if (rc == 0 && action == QLatin1String("use")) m_chainBypassed = false;
        emit chainChanged();
        if (rc != 0)
            setStatus(err.isEmpty() ? QStringLiteral("%1 %2 failed (rc %3)").arg(p->program(), action).arg(rc)
                                    : err);
        else
            setStatus(last.isEmpty() ? QStringLiteral("chain %1").arg(action) : last);
        p->deleteLater();
        QTimer::singleShot(1200, this, &EchoModel::refreshChain);
    });
    p->start(prog, QStringList{action} + args);
}

// True chain bypass (routing/mute, never a restart). Distinct from any
// DSP-level bypass the plugin itself may have.
void EchoModel::toggleChainBypass()
{
    if (m_chainBusy || !m_chainOn) return;
    if (m_chainBypassed)
        runCtlAction(QStringLiteral("use"), {},
                     QStringLiteral("routing audio back through the chain…"));
    else
        runCtlAction(QStringLiteral("bypass"), {},
                     QStringLiteral("bypassing the chain — audio goes straight to hardware, no restart…"));
}

// Input/output selection (like huruamp's pickers). Selections are applied
// optimistically; the status poll corrects them if the ctl command failed.
// Applying one restarts PipeWire — the busy text says so.
void EchoModel::setInputIndex(int index)
{
    // Only an in-flight ctl command blocks the choice: gating on m_ctlProc
    // too meant any selection that landed while the 3 s status poll owned it
    // was dropped (the ComboBox had already moved, so it silently reverted).
    if (m_chainBusy) return;
    if (index < 0 || index >= m_inputRaws.size()) return;
    const QString raw = m_inputRaws.value(index);
    if (raw == m_inputRaw) return;
    m_inputRaw = raw;
    emit devicesChanged();
    runCtlAction(QStringLiteral("input"), QStringList{raw},
                 QStringLiteral("switching chain input — PipeWire restarts, audio drops ~2 s…"));
}

void EchoModel::setOutputIndex(int index)
{
    if (m_chainBusy) return;
    if (index < 0 || index >= m_outputRaws.size()) return;
    const QString raw = m_outputRaws.value(index);
    if (raw == m_outputRaw) return;
    m_outputRaw = raw;
    emit devicesChanged();
    runCtlAction(QStringLiteral("output"), QStringList{raw},
                 QStringLiteral("switching chain output — PipeWire restarts, audio drops ~2 s…"));
}

void EchoModel::refreshDevices()
{
    if (m_devProc) return;
    if (m_demo) {  // a demo render must not depend on this machine's session
        seedDemoDevices();
        return;
    }
    startDeviceFetch(true);
}

void EchoModel::startDeviceFetch(bool sources)
{
    const QString prog = m_ctlPath;
    QProcess *p = new QProcess(this);
    m_devProc = p;
    connect(p, &QProcess::errorOccurred, this, [this, p, sources](QProcess::ProcessError) {
        if (m_devProc == p) m_devProc = nullptr;
        p->deleteLater();
        if (sources) startDeviceFetch(false);
    });
    connect(p, qOverload<int, QProcess::ExitStatus>(&QProcess::finished),
            this, [this, p, sources](int rc, QProcess::ExitStatus) {
        if (m_devProc != p) { p->deleteLater(); return; }
        m_devProc = nullptr;
        if (rc == 0)
            parseDevices(sources, QString::fromLocal8Bit(p->readAllStandardOutput()));
        p->deleteLater();
        if (sources) startDeviceFetch(false);
    });
    p->start(prog, QStringList{sources ? QStringLiteral("sources") : QStringLiteral("sinks")});
}

// The ctl's sources/sinks output is "name<TAB>description" per line.
void EchoModel::parseDevices(bool sources, const QString &out)
{
    QStringList raws;
    QStringList labels;
    if (sources) {
        raws << QStringLiteral("system");
        labels << QStringLiteral("System audio (huruecho.sink)");
    }
    const QStringList lines = out.split(QLatin1Char('\n'));
    for (const QString &line : lines) {
        const QStringList parts = line.split(QLatin1Char('\t'));
        if (parts.isEmpty()) continue;
        const QString name = parts.value(0).trimmed();
        if (name.isEmpty()) continue;
        const QString desc = parts.value(1).trimmed();
        raws << name;
        labels << (desc.isEmpty() ? name : desc);
    }
    // Keep a selection that is no longer listed (unplugged mic, renamed sink)
    // in the list, marked, instead of silently falling back to entry 0 —
    // otherwise the picker claims "System audio" while the chain still taps
    // the missing device.
    if (sources) {
        if (!raws.contains(m_inputRaw)) {
            raws << m_inputRaw;
            labels << m_inputRaw + QStringLiteral(" (not present)");
        }
        m_inputLabels = labels;
        m_inputRaws = raws;
    } else {
        if (!m_outputRaw.isEmpty() && !raws.contains(m_outputRaw)) {
            raws << m_outputRaw;
            labels << m_outputRaw + QStringLiteral(" (not present)");
        }
        m_outputRaws = raws;
        m_outputLabels = labels;
    }
    emit devicesChanged();
}

// Placeholder in/out entries for --demo: the pickers are part of the window,
// so an offscreen render should show them filled without asking the host's
// PipeWire session for anything.
void EchoModel::seedDemoDevices()
{
    m_inputRaws = { QStringLiteral("system"),
                    QStringLiteral("alsa_input.pci-0000_00_1f.3.analog-stereo"),
                    QStringLiteral("alsa_output.pci-0000_00_1f.3.analog-stereo.monitor") };
    m_inputLabels = { QStringLiteral("System audio (huruecho.sink)"),
                      QStringLiteral("Built-in Microphone"),
                      QStringLiteral("Monitor of Built-in Speakers") };
    m_outputRaws = { QStringLiteral("alsa_output.pci-0000_00_1f.3.analog-stereo") };
    m_outputLabels = { QStringLiteral("Built-in Speakers") };
    m_inputRaw = QStringLiteral("system");
    m_outputRaw = m_outputRaws.value(0);
    emit devicesChanged();
}

void EchoModel::toggleChain()
{
    if (m_chainBusy) return;
    m_chainBusy = true;
    emit chainChanged();
    setStatus(m_chainOn ? QStringLiteral("disabling the huruecho chain — PipeWire restarts, audio drops ~2 s…")
                        : QStringLiteral("enabling the huruecho chain — PipeWire restarts, audio drops ~2 s…"));
    m_ctlProc = new QProcess(this);
    // While racked this button drives the rack chain (hururack-ctl), as
    // the sibling windows do; standalone it drives our own chain.
    m_ctlProc->start(activeCtlPath(), {m_chainOn ? QStringLiteral("off") : QStringLiteral("on")});
    connect(m_ctlProc, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
            [this](int code, QProcess::ExitStatus st) {
                QProcess *proc = m_ctlProc;
                m_ctlProc = nullptr;
                const QString out = QString::fromLocal8Bit(proc->readAllStandardOutput() + proc->readAllStandardError());
                m_chainBusy = false;
                if (st != QProcess::NormalExit || code != 0)
                    setStatus(QStringLiteral("ctl failed: ") + out.trimmed().split('\n').last());
                else
                    setStatus(out.trimmed().split('\n').last());
                if (proc) proc->deleteLater();
                emit chainChanged();
                QTimer::singleShot(1200, this, &EchoModel::refreshChain);
            });
    connect(m_ctlProc, &QProcess::errorOccurred, this, [this](QProcess::ProcessError err) {
        if (err != QProcess::FailedToStart) return;
        QProcess *proc = m_ctlProc;
        m_ctlProc = nullptr;
        m_chainBusy = false;
        if (proc) proc->deleteLater();
        setStatus(QStringLiteral("could not run %1").arg(activeCtlPath()));
        emit chainChanged();
    });
}
