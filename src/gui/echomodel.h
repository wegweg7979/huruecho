#pragma once

#include <QObject>
#include <QProcess>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVariantList>
#include <QVector>

#include "huruecho_dsp.h"
#include "huruecho_shared.h"

// The model behind the huruecho window: owns the preset, edits it, writes it to
// the shared file the LADSPA plugin reads, reads back the engine's spectrum and
// levels, and drives the huruecho-ctl sink chain.
class EchoModel : public QObject
{
    Q_OBJECT
    Q_PROPERTY(int mode READ mode NOTIFY changed)
    Q_PROPERTY(QString modeName READ modeName NOTIFY changed)
    Q_PROPERTY(double repeatRate READ repeatRate NOTIFY changed)
    Q_PROPERTY(double intensity READ intensity NOTIFY changed)
    Q_PROPERTY(double bass READ bass NOTIFY changed)
    Q_PROPERTY(double treble READ treble NOTIFY changed)
    Q_PROPERTY(double echoVol READ echoVol NOTIFY changed)
    Q_PROPERTY(double reverbVol READ reverbVol NOTIFY changed)
    Q_PROPERTY(double wow READ wow NOTIFY changed)
    Q_PROPERTY(double drive READ drive NOTIFY changed)
    Q_PROPERTY(double inputDb READ inputDb NOTIFY changed)
    Q_PROPERTY(double outputDb READ outputDb NOTIFY changed)
    Q_PROPERTY(double head1Ms READ head1Ms NOTIFY changed)
    Q_PROPERTY(double head2Ms READ head2Ms NOTIFY changed)
    Q_PROPERTY(double head3Ms READ head3Ms NOTIFY changed)
    Q_PROPERTY(QVariantList headsActive READ headsActive NOTIFY changed)
    Q_PROPERTY(bool reverbActive READ reverbActive NOTIFY changed)
    Q_PROPERTY(QVariantList spectrum READ spectrum NOTIFY metersChanged)
    Q_PROPERTY(double levelIn READ levelIn NOTIFY metersChanged)
    Q_PROPERTY(double levelOut READ levelOut NOTIFY metersChanged)
    Q_PROPERTY(bool pluginRunning READ pluginRunning NOTIFY metersChanged)
    Q_PROPERTY(QStringList presets READ presets NOTIFY presetsChanged)
    Q_PROPERTY(QString presetName READ presetName NOTIFY presetChanged)
    Q_PROPERTY(bool chainOn READ chainOn NOTIFY chainChanged)
    Q_PROPERTY(bool chainBusy READ chainBusy NOTIFY chainChanged)
    Q_PROPERTY(bool chainBypassed READ chainBypassed NOTIFY chainChanged)
    Q_PROPERTY(bool racked READ racked NOTIFY chainChanged)
    Q_PROPERTY(int rackSlot READ rackSlot NOTIFY chainChanged)
    Q_PROPERTY(QStringList inputLabels READ inputLabels NOTIFY devicesChanged)
    Q_PROPERTY(QStringList outputLabels READ outputLabels NOTIFY devicesChanged)
    Q_PROPERTY(QString input READ input NOTIFY devicesChanged)
    Q_PROPERTY(QString output READ output NOTIFY devicesChanged)
    Q_PROPERTY(QString inputRaw READ inputRaw NOTIFY devicesChanged)
    Q_PROPERTY(int inputIndex READ inputIndex NOTIFY devicesChanged)
    Q_PROPERTY(int outputIndex READ outputIndex NOTIFY devicesChanged)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY historyChanged)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY historyChanged)
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    Q_PROPERTY(QString ctlPath READ ctlPath CONSTANT)
    Q_PROPERTY(QString sharedPath READ sharedPath CONSTANT)

public:
    explicit EchoModel(const QString &ctlPath = {}, QObject *parent = nullptr);
    ~EchoModel() override;

    // scalar reads
    int mode() const { return m_p.mode; }
    QString modeName() const;
    double repeatRate() const { return m_p.repeat_rate; }
    double intensity() const { return m_p.intensity; }
    double bass() const { return m_p.bass; }
    double treble() const { return m_p.treble; }
    double echoVol() const { return m_p.echo_vol; }
    double reverbVol() const { return m_p.reverb_vol; }
    double wow() const { return m_p.wow; }
    double drive() const { return m_p.drive; }
    double inputDb() const { return m_p.input_db; }
    double outputDb() const { return m_p.output_db; }

    // canvas helpers: head delays for the current repeat rate and the mode
    // selector's head/reverb gating.
    double head1Ms() const { return double(he_head_ms(1, m_p.repeat_rate)); }
    double head2Ms() const { return double(he_head_ms(2, m_p.repeat_rate)); }
    double head3Ms() const { return double(he_head_ms(3, m_p.repeat_rate)); }
    QVariantList headsActive() const;
    bool reverbActive() const;

    QVariantList spectrum() const;
    double levelIn() const { return m_levelIn; }
    double levelOut() const { return m_levelOut; }
    bool pluginRunning() const { return m_running; }
    QStringList presets() const { return m_presets; }
    QString presetName() const { return m_presetName; }
    bool chainOn() const { return m_chainOn; }
    bool chainBusy() const { return m_chainBusy; }
    bool chainBypassed() const { return m_chainBypassed; }
    bool racked() const { return m_racked; }
    int rackSlot() const { return m_rackSlot; }
    QStringList inputLabels() const { return m_inputLabels; }
    QStringList outputLabels() const { return m_outputLabels; }
    QString input() const
    {
        const int i = m_inputRaws.indexOf(m_inputRaw);
        return i >= 0 ? m_inputLabels.value(i) : m_inputRaw;
    }
    QString output() const
    {
        const int i = m_outputRaws.indexOf(m_outputRaw);
        if (i >= 0) return m_outputLabels.at(i);
        return m_outputRaw.isEmpty() ? QStringLiteral("(unset)") : m_outputRaw;
    }
    QString inputRaw() const { return m_inputRaw; }
    // Indexes for the in/out ComboBoxes. Binding currentIndex on a *label* is
    // both ambiguous (two devices can share a description) and dead after the
    // first activation (ComboBox assigns the property, which kills the
    // binding), so the picker binds on the index derived from the raw name.
    int inputIndex() const
    {
        const int i = m_inputRaws.indexOf(m_inputRaw);
        return i >= 0 ? i : 0;
    }
    int outputIndex() const
    {
        const int i = m_outputRaws.indexOf(m_outputRaw);
        return i >= 0 ? i : 0;
    }
    bool canUndo() const { return !m_undo.isEmpty(); }
    bool canRedo() const { return !m_redo.isEmpty(); }
    QString status() const { return m_status; }
    QString ctlPath() const { return m_ctlPath; }
    QString sharedPath() const { return m_sharedPath; }

    // raw access for tests
    const HePreset &preset() const { return m_p; }
    void setRawPreset(const HePreset &p);

    // ---- invokable API used by the QML window ----
    Q_INVOKABLE void setParam(const QString &key, double value);
    Q_INVOKABLE void setMode(int value);
    Q_INVOKABLE void undo();
    Q_INVOKABLE void redo();
    Q_INVOKABLE void loadPreset(const QString &nameOrPath);
    Q_INVOKABLE void reset();
    Q_INVOKABLE void toggleChain();
    Q_INVOKABLE void toggleChainBypass();
    Q_INVOKABLE void setInputIndex(int index);
    Q_INVOKABLE void setOutputIndex(int index);
    Q_INVOKABLE void refreshDevices();
    Q_INVOKABLE void demoSeed();

signals:
    void changed();
    void presetChanged();
    void presetsChanged();
    void metersChanged();
    void chainChanged();
    void devicesChanged();
    void historyChanged();
    void statusChanged();

private slots:
    void pollMeters();
    void refreshChain();
    void refreshChainStatus();
    QString activeCtlPath() const;
    void runCtlAction(const QString &action, const QStringList &args, const QString &busyText);
    void startDeviceFetch(bool sources);
    void parseDevices(bool sources, const QString &out);

private:
    void commit();
    void pushUndo();
    void scanPresets();
    void loadLast();
    void saveLast() const;
    void setStatus(const QString &s);
    void seedDemoDevices();

    HePreset m_p;
    HeShared *m_shared = nullptr;
    QString m_sharedPath;
    QString m_ctlPath;
    QString m_presetName;
    QString m_status;
    QStringList m_presets;
    QString m_stateDir;
    QVector<HePreset> m_undo, m_redo;
    QVariantList m_demoSpectrum;
    double m_levelIn = -120.0, m_levelOut = -120.0;
    bool m_running = false;
    bool m_chainOn = false, m_chainBusy = false;
    QProcess *m_ctlProc = nullptr;
    bool m_chainBypassed = false;
    // hururack slot membership (`hururack --slot-of huruecho_tape_echo`),
    // refreshed from the chain poll: while racked the rack owns routing.
    bool m_racked = false;
    int m_rackSlot = -1;
    QProcess *m_probeProc = nullptr;
    QString m_rackBinPath;
    QString m_rackCtlPath;
    QStringList m_inputRaws{QStringLiteral("system")};
    QStringList m_inputLabels{QStringLiteral("System audio (huruecho.sink)")};
    QStringList m_outputRaws;
    QStringList m_outputLabels;
    QString m_inputRaw = QStringLiteral("system");
    QString m_outputRaw;
    QProcess *m_devProc = nullptr;
    bool m_demo = false;
    QTimer m_meterPoll, m_chainPoll;
};
