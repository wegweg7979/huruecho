// Model tests for huruecho-gui: preset interaction, mode/head helpers,
// undo/redo, shared mmap hand-off, presets on disk, and the chain toggle
// against a fake ctl.
#include <QtTest>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTextStream>

#include "echomodel.h"
#include "huruecho_shared.h"

static QString writeScript(const QString &dir, const QString &name, const QString &body)
{
    const QString path = dir + '/' + name;
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return {};
    QTextStream(&f) << body;
    f.close();
    QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner |
                                  QFile::ReadGroup | QFile::ExeGroup | QFile::ReadOther | QFile::ExeOther);
    return path;
}

class GuiTests : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void init();
    void cleanup();

    void defaultsAndScalarEditing();
    void sharedMmapHandoff();
    void undoRedo();
    void loadPresetFromDisk();
    void chainToggleWithFakeCtl();
    void rackedLocksRouting();
    void demoSeedHasSpectrum();

private:
    QTemporaryDir *m_tmp = nullptr;
    QString m_oldRuntime, m_oldConfig, m_oldState, m_oldCtl, m_oldRackBin, m_oldRackCtl;
};

void GuiTests::initTestCase()
{
    QStandardPaths::setTestModeEnabled(true);
    // Keep every test out of the real rack unless a test opts in.
    qputenv("HURUECHO_RACK_BIN", "/nonexistent/hururack");
    qputenv("HURUECHO_RACK_CTL", "/nonexistent/hururack-ctl");
}

void GuiTests::init()
{
    m_tmp = new QTemporaryDir;
    QVERIFY(m_tmp->isValid());
    m_oldRuntime = QString::fromLocal8Bit(qgetenv("XDG_RUNTIME_DIR"));
    m_oldConfig = QString::fromLocal8Bit(qgetenv("XDG_CONFIG_HOME"));
    m_oldState = QString::fromLocal8Bit(qgetenv("XDG_STATE_HOME"));
    m_oldCtl = QString::fromLocal8Bit(qgetenv("HURUECHO_CTL"));
    m_oldRackBin = QString::fromLocal8Bit(qgetenv("HURUECHO_RACK_BIN"));
    m_oldRackCtl = QString::fromLocal8Bit(qgetenv("HURUECHO_RACK_CTL"));
    qputenv("XDG_RUNTIME_DIR", m_tmp->path().toUtf8());
    qputenv("XDG_CONFIG_HOME", (m_tmp->path() + "/config").toUtf8());
    qputenv("XDG_STATE_HOME", (m_tmp->path() + "/state").toUtf8());
}

void GuiTests::cleanup()
{
    qunsetenv("HURUECHO_SHARED");
    if (m_oldRuntime.isEmpty()) qunsetenv("XDG_RUNTIME_DIR"); else qputenv("XDG_RUNTIME_DIR", m_oldRuntime.toUtf8());
    if (m_oldConfig.isEmpty()) qunsetenv("XDG_CONFIG_HOME"); else qputenv("XDG_CONFIG_HOME", m_oldConfig.toUtf8());
    if (m_oldState.isEmpty()) qunsetenv("XDG_STATE_HOME"); else qputenv("XDG_STATE_HOME", m_oldState.toUtf8());
    if (m_oldCtl.isEmpty()) qunsetenv("HURUECHO_CTL"); else qputenv("HURUECHO_CTL", m_oldCtl.toUtf8());
    if (m_oldRackBin.isEmpty()) qunsetenv("HURUECHO_RACK_BIN"); else qputenv("HURUECHO_RACK_BIN", m_oldRackBin.toUtf8());
    if (m_oldRackCtl.isEmpty()) qunsetenv("HURUECHO_RACK_CTL"); else qputenv("HURUECHO_RACK_CTL", m_oldRackCtl.toUtf8());
    delete m_tmp;
    m_tmp = nullptr;
}

void GuiTests::defaultsAndScalarEditing()
{
    EchoModel eq;
    // he_preset_default(): mode 7, repeat_rate .5, intensity .35, bass/treble
    // .5, echo .5, reverb .3, wow/drive .35, in/out 0 dB
    QCOMPARE(eq.mode(), 7);
    QVERIFY(qAbs(eq.repeatRate() - 0.5) < 1e-5);
    QVERIFY(qAbs(eq.intensity() - 0.35) < 1e-5);
    QVERIFY(qAbs(eq.bass() - 0.5) < 1e-5);
    QVERIFY(qAbs(eq.treble() - 0.5) < 1e-5);
    QVERIFY(qAbs(eq.echoVol() - 0.5) < 1e-5);
    QVERIFY(qAbs(eq.reverbVol() - 0.3) < 1e-5);
    QVERIFY(qAbs(eq.wow() - 0.35) < 1e-5);
    QVERIFY(qAbs(eq.drive() - 0.35) < 1e-5);
    QCOMPARE(eq.inputDb(), 0.0);
    QCOMPARE(eq.outputDb(), 0.0);
    QVERIFY(eq.presetName().isEmpty());
    QVERIFY(!eq.modeName().isEmpty());
    QCOMPARE(eq.modeName(), QStringLiteral("7 · head 3 + reverb"));

    // head delays: h1 = 177-108*rr (123 at .5, 69 at 1, 177 at 0)
    QVERIFY(qAbs(eq.head1Ms() - 123.0) < 0.01);
    QVERIFY(qAbs(eq.head2Ms() - 234.0) < 0.01);
    QVERIFY(qAbs(eq.head3Ms() - 339.0) < 0.01);
    eq.setParam("repeatRate", 1.0);
    QVERIFY(qAbs(eq.head1Ms() - 69.0) < 0.01);
    eq.setParam("repeat_rate", 0.0);
    QVERIFY(qAbs(eq.head1Ms() - 177.0) < 0.01);
    QVERIFY(qAbs(eq.head2Ms() - 337.0) < 0.01);
    QVERIFY(qAbs(eq.head3Ms() - 489.0) < 0.01);

    // clamps (mode is bounded to the selector range, scalars to 0..1 / dB)
    eq.setParam("mode", 99.0);
    QCOMPARE(eq.mode(), 12);
    eq.setParam("echoVol", 2.0);
    QCOMPARE(eq.echoVol(), 1.0);
    eq.setParam("input", 99.0);
    QCOMPARE(eq.inputDb(), 24.0);

    // mode selector gating
    eq.setMode(1);
    QCOMPARE(eq.mode(), 1);
    QCOMPARE(eq.headsActive(), QVariantList({1, 0, 0}));
    QVERIFY(!eq.reverbActive());
    eq.setMode(4);
    QCOMPARE(eq.headsActive(), QVariantList({0, 1, 1}));
    QVERIFY(!eq.reverbActive());
    eq.setMode(12);
    QCOMPARE(eq.headsActive(), QVariantList({0, 0, 0}));
    QVERIFY(eq.reverbActive());
    QVERIFY(eq.modeName().contains(QStringLiteral("reverb only")));
    eq.setMode(11);
    QCOMPARE(eq.headsActive(), QVariantList({1, 1, 1}));
    QVERIFY(eq.reverbActive());

    QVERIFY(eq.canUndo());
}

void GuiTests::sharedMmapHandoff()
{
    EchoModel eq;
    QVERIFY(!eq.sharedPath().isEmpty());
    eq.setMode(11);
    eq.setParam("intensity", 0.42);
    eq.setParam("echoVol", 0.66);
    eq.setParam("repeatRate", 0.25);

    HeShared *sh = he_shared_open(eq.sharedPath().toLocal8Bit().constData(), 0);
    QVERIFY2(sh, "shared file was not created by the model");
    HePreset got;
    QVERIFY(he_shared_read_params(sh, &got));
    QCOMPARE(got.mode, 11);
    QCOMPARE(got.intensity, 0.42f);
    QCOMPARE(got.echo_vol, 0.66f);
    QCOMPARE(got.repeat_rate, 0.25f);
    he_shared_close(sh);
}

void GuiTests::undoRedo()
{
    EchoModel eq;
    eq.setParam("intensity", 0.9);
    eq.setParam("echoVol", 0.2);
    QVERIFY(eq.canUndo());
    eq.undo();
    QVERIFY(qAbs(eq.intensity() - 0.9) < 1e-5);
    QVERIFY(qAbs(eq.echoVol() - 0.5) < 1e-5);
    QVERIFY(eq.canRedo());
    eq.redo();
    QVERIFY(qAbs(eq.echoVol() - 0.2) < 1e-5);
    eq.undo();
    eq.setMode(3); // new edit drops redo
    QVERIFY(!eq.canRedo());
    QCOMPARE(eq.mode(), 3);
}

void GuiTests::loadPresetFromDisk()
{
    EchoModel eq;
    const QString path = QStringLiteral(HURUECHO_SOURCE_DIR "/presets/surf.echo");
    eq.loadPreset(path);
    QCOMPARE(eq.presetName(), QStringLiteral("surf"));
    QCOMPARE(eq.mode(), 7);
    QVERIFY(qAbs(eq.intensity() - 0.5) < 1e-5);
    QVERIFY(qAbs(eq.bass() - 0.55) < 1e-5);
    QVERIFY(qAbs(eq.treble() - 0.65) < 1e-5);
    QVERIFY(qAbs(eq.echoVol() - 0.45) < 1e-5);
    QVERIFY(qAbs(eq.reverbVol() - 0.5) < 1e-5);
    QVERIFY(eq.reverbActive());

    // editing clears the loaded preset name
    eq.setParam("intensity", 0.11);
    QVERIFY(eq.presetName().isEmpty());

    // last.echo remembers the state for the next window start
    EchoModel again;
    QVERIFY(qAbs(again.intensity() - 0.11) < 1e-6);
    QCOMPARE(again.mode(), 7);
    QVERIFY(qAbs(again.treble() - 0.65) < 1e-5);
}

void GuiTests::chainToggleWithFakeCtl()
{
    const QString confDir = m_tmp->path() + "/config/pipewire/pipewire.conf.d";
    QDir().mkpath(confDir);
    const QString conf = confDir + "/90-huruecho-sink.conf";
    const QString log = m_tmp->path() + "/ctl.log";
    const QString ctl = writeScript(m_tmp->path(), "huruecho-ctl",
        QStringLiteral("#!/bin/sh\n"
                       "printf '%s\\n' \"$*\" >> '%1'\n"
                       "case \"$1\" in\n"
                       "  status)\n"
                       "    echo 'plugin:   /tmp/huruecho.so'\n"
                       "    echo \"conf:     $(if [ -f '%2' ]; then echo '%2'; else echo '(none)'; fi)\"\n"
                       "    echo 'target:   dryrun.sink'\n"
                       "    inp=system; [ -f \"$(dirname '%2')/input.marker\" ] && inp=$(cat \"$(dirname '%2')/input.marker\"); echo \"input:    $inp\"\n"
                       "    byp=no; [ -f \"$(dirname '%2')/bypassed.marker\" ] && byp=yes; echo \"bypassed: $byp\"\n"
                       "    ;;\n"
                       "  on)  rm -f \"$(dirname '%2')/bypassed.marker\"; echo 'chain enabled' > '%2'; echo 'huruecho chain enabled (target: dryrun.sink)' ;;\n"
                       "  off) rm -f '%2' \"$(dirname '%2')/bypassed.marker\"; echo 'removed huruecho config' ;;\n"
                       "  bypass) touch \"$(dirname '%2')/bypassed.marker\"; echo 'bypassed: all streams go straight to hardware' ;;\n"
                       "  use) rm -f \"$(dirname '%2')/bypassed.marker\"; echo 'default sink -> huruecho' ;;\n"
                       "  sources) printf 'alsa_input.pci.hw-mic\\tBuilt-in Microphone\\n' ;;\n"
                       "  sinks) printf 'dryrun.sink\\tDry-run Sink\\n' ;;\n"
                       "  input) printf '%s' \"$2\" > \"$(dirname '%2')/input.marker\"; echo \"input -> $2 (chain restarting)\" ;;\n"
                       "  output) echo \"output -> $2 (chain restarting)\" ;;\n"
                       "esac\n").arg(log, conf));
    QVERIFY(!ctl.isEmpty());

    EchoModel eq(ctl);
    QTRY_VERIFY_WITH_TIMEOUT(!eq.chainOn(), 3000);
    eq.toggleChain();
    QVERIFY(eq.chainBusy());
    QTRY_VERIFY_WITH_TIMEOUT(!eq.chainBusy(), 5000);
    QVERIFY2(QFile::exists(conf), "fake ctl on did not write the config");
    QVERIFY2(eq.status().contains("enabled"), qPrintable(eq.status()));
    QTRY_VERIFY_WITH_TIMEOUT(eq.chainOn(), 5000);
    // true chain bypass toggle + device pickers (fake ctl handles both)
    eq.toggleChainBypass();
    QTRY_VERIFY_WITH_TIMEOUT(eq.chainBypassed() && !eq.chainBusy(), 5000);
    QTRY_VERIFY_WITH_TIMEOUT(eq.inputLabels().size() >= 2 && eq.outputLabels().size() >= 1, 5000);
    QCOMPARE(eq.inputLabels().value(0), QStringLiteral("System audio (huruecho.sink)"));
    QCOMPARE(eq.input(), QStringLiteral("System audio (huruecho.sink)"));
    QCOMPARE(eq.inputIndex(), 0);
    QCOMPARE(eq.inputRaw(), QStringLiteral("system"));
    eq.setInputIndex(1);
    QCOMPARE(eq.input(), QStringLiteral("Built-in Microphone"));
    QCOMPARE(eq.inputIndex(), 1); // the ComboBox binds on this, not on the label
    QCOMPARE(eq.inputRaw(), QStringLiteral("alsa_input.pci.hw-mic"));
    QTRY_VERIFY_WITH_TIMEOUT(!eq.chainBusy(), 5000);
    QVERIFY2(eq.status().contains(QStringLiteral("input -> alsa_input.pci.hw-mic")),
             qPrintable(eq.status()));
    eq.setOutputIndex(0); // already selected: no command, no restart
    QTRY_VERIFY_WITH_TIMEOUT(!eq.chainBusy(), 5000);
    eq.setInputIndex(0);
    QTRY_VERIFY_WITH_TIMEOUT(!eq.chainBusy(), 5000);
    QCOMPARE(eq.input(), QStringLiteral("System audio (huruecho.sink)"));
    QCOMPARE(eq.inputIndex(), 0);
    eq.toggleChain();
    QTRY_VERIFY_WITH_TIMEOUT(!eq.chainBusy(), 5000);
    QVERIFY(!QFile::exists(conf));
    QTRY_VERIFY_WITH_TIMEOUT(!eq.chainOn(), 5000);
    QFile f(log);
    QVERIFY(f.open(QIODevice::ReadOnly));
    const QString calls = QString::fromLatin1(f.readAll());
    QVERIFY(calls.contains("status"));
    QVERIFY(calls.contains("on"));
    QVERIFY(calls.contains("off"));
}

void GuiTests::demoSeedHasSpectrum()
{
    EchoModel eq;
    eq.demoSeed();
    QCOMPARE(eq.spectrum().size(), int(HE_BINS));
    QCOMPARE(eq.presetName(), QStringLiteral("psych"));
    QCOMPARE(eq.mode(), 11);
    QVERIFY(qAbs(eq.repeatRate() - 0.45) < 1e-5);
    QVERIFY(eq.pluginRunning());
    QCOMPARE(eq.headsActive(), QVariantList({1, 1, 1}));
    QVERIFY(eq.reverbActive());
}

// While huruecho_tape_echo is a hururack slot the rack owns routing: the
// model must report racked (slot 0 from the stub `hururack`), so Main.qml
// disables the pickers and the ctl refuses input/output/retarget
// (ctl-check covers the refusal). A stub exiting 1 (--slot-of rc 1, or the
// binary absent) must leave the model exactly as today.
void GuiTests::rackedLocksRouting()
{
    const QString dir = m_tmp->path() + "/rackbin";
    QVERIFY(QDir().mkpath(dir));
    const QString rackBin = writeScript(dir, "hururack",
        "#!/bin/sh\nif [ \"$1\" = --slot-of ]; then echo 0; exit 0; fi\nexit 1\n");
    const QString rackCtl = writeScript(dir, "hururack-ctl",
        "#!/bin/sh\n"
        "case \"$1\" in\n"
        "  status) printf 'conf:     /tmp/90-hururack-sink.conf\\ntarget:   dryrun.sink\\ninput:    system\\nbypassed: no\\n' ;;\n"
        "esac\n");
    // Standalone ctl passed explicitly: once the rack stub stops claiming
    // the slot, its status (conf absent) is what clears chainOn — no
    // reliance on a system-installed huruecho-ctl.
    const QString ctl = writeScript(dir, "huruecho-ctl",
        "#!/bin/sh\n"
        "case \"$1\" in\n"
        "  status) printf 'conf:     (none)\\ntarget:   dryrun.sink\\ninput:    system\\nbypassed: no\\n' ;;\n"
        "  sources) printf 'alsa_input.pci.hw-mic\\tBuilt-in Microphone\\n' ;;\n"
        "  sinks) printf 'dryrun.sink\\tDry-run Sink\\n' ;;\n"
        "esac\n");
    QVERIFY(!rackBin.isEmpty() && !rackCtl.isEmpty() && !ctl.isEmpty());
    qputenv("HURUECHO_RACK_BIN", rackBin.toUtf8());
    qputenv("HURUECHO_RACK_CTL", rackCtl.toUtf8());

    EchoModel eq(ctl);
    QTRY_VERIFY_WITH_TIMEOUT(eq.racked(), 3000);
    QCOMPARE(eq.rackSlot(), 0);
    QTRY_VERIFY_WITH_TIMEOUT(eq.chainOn(), 3000);

    // The stub now says "not a slot": the next poll must clear the lock.
    QVERIFY(!writeScript(dir, "hururack", "#!/bin/sh\nexit 1\n").isEmpty());
    QTRY_VERIFY_WITH_TIMEOUT(!eq.racked(), 8000);
    QCOMPARE(eq.rackSlot(), -1);
    QTRY_VERIFY_WITH_TIMEOUT(!eq.chainOn(), 3000);
}

QTEST_MAIN(GuiTests)
#include "gui_tests.moc"
