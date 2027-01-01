// QML wiring: load the real Main.qml offscreen and drive the mode strip and
// device pickers, asserting the model changed.
#include <QtTest>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlExpression>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTextStream>

#include "echomodel.h"
#include "theme.h"

static QQuickItem *findByName(QQuickItem *root, const QString &name)
{
    if (!root) return nullptr;
    if (root->objectName() == name) return root;
    for (QQuickItem *c : root->childItems()) {
        if (QQuickItem *f = findByName(c, name)) return f;
    }
    return nullptr;
}

class QmlWiringTests : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void modeButtonsSetMode();
    void chainButtonStaysClickable();
    void devicePickersFollowModel();
    void rackedLocksPickers();
};

void QmlWiringTests::initTestCase()
{
    QStandardPaths::setTestModeEnabled(true);
    // Keep the window tests off the user's live rack unless a test opts in.
    qputenv("HURUECHO_RACK_BIN", "/nonexistent/hururack");
    qputenv("HURUECHO_RACK_CTL", "/nonexistent/hururack-ctl");
}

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

static bool loadWindow(EchoModel &eq, Theme &theme, QQmlApplicationEngine &engine, QQuickWindow *&window)
{
    engine.rootContext()->setContextProperty(QStringLiteral("theme"), &theme);
    engine.rootContext()->setContextProperty(QStringLiteral("echo"), &eq);
    engine.load(QUrl::fromLocalFile(QStringLiteral(HURUECHO_SOURCE_DIR "/src/gui/Main.qml")));
    if (engine.rootObjects().isEmpty()) return false;
    window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
    if (!window) return false;
    window->resize(1220, 800);
    window->show();
    QTest::qWait(350);
    return true;
}

// Every test re-pins the sandbox + rack env (a previous test's tmpdir and
// stubs must not leak in), except the racked test which opts in below.
static void pinSandbox(const QTemporaryDir &tmp)
{
    qputenv("XDG_CONFIG_HOME", (tmp.path() + "/config").toUtf8());
    qputenv("XDG_RUNTIME_DIR", tmp.path().toUtf8());
    qputenv("XDG_STATE_HOME", (tmp.path() + "/state").toUtf8());
    qunsetenv("HURUECHO_SHARED");
    qputenv("HURUECHO_RACK_BIN", "/nonexistent/hururack");
    qputenv("HURUECHO_RACK_CTL", "/nonexistent/hururack-ctl");
}

void QmlWiringTests::modeButtonsSetMode()
{
    QTemporaryDir tmp;
    pinSandbox(tmp);
    qputenv("HURUECHO_CTL", "/nonexistent/huruecho-ctl");

    EchoModel eq;
    QCOMPARE(eq.mode(), 7);

    Theme theme(QStringLiteral("/nonexistent"));
    QQmlApplicationEngine engine;
    QQuickWindow *window = nullptr;
    QVERIFY2(loadWindow(eq, theme, engine, window), "Main.qml failed to load");
    QVERIFY(findByName(window->contentItem(), QStringLiteral("echoCanvas")));
    QVERIFY(findByName(window->contentItem(), QStringLiteral("chainButton")));
    QVERIFY(findByName(window->contentItem(), QStringLiteral("bypassButton")));
    QVERIFY(findByName(window->contentItem(), QStringLiteral("inputPicker")));
    QVERIFY(findByName(window->contentItem(), QStringLiteral("outputPicker")));
    QVERIFY(findByName(window->contentItem(), QStringLiteral("devicesRefresh")));
    QVERIFY(findByName(window->contentItem(), QStringLiteral("statusText")));
    QVERIFY(findByName(window->contentItem(), QStringLiteral("rackHint")));
    for (int i = 0; i < 12; ++i)
        QVERIFY2(findByName(window->contentItem(), QStringLiteral("modeButton%1").arg(i)),
                 qPrintable(QStringLiteral("modeButton%1 not found").arg(i)));

    // Clicking mode button index 4 must drive the model to mode 5 — this is
    // the assertion that fails if the strip is not wired to setMode.
    QQuickItem *btn = findByName(window->contentItem(), QStringLiteral("modeButton4"));
    QVERIFY(btn);
    const QPointF c = btn->mapToScene(QPointF(btn->width() / 2, btn->height() / 2));
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, QPoint(int(c.x()), int(c.y())));
    QTest::qWait(120);
    QCOMPARE(eq.mode(), 5);
    QVERIFY(eq.reverbActive());
    QCOMPARE(eq.headsActive(), QVariantList({1, 0, 0}));
}

// Regression: the footer is a RowLayout and the bypass button appears when the
// chain turns on. Sizing those buttons with plain width/height left the row
// un-relaid, so bypass overlapped the chain button and made chain-off
// unclickable. Assert both the geometry and that chain-off still responds.
void QmlWiringTests::chainButtonStaysClickable()
{
    QTemporaryDir tmp;
    pinSandbox(tmp);
    const QString bin = tmp.path() + "/bin";
    QVERIFY(QDir().mkpath(bin));
    const QString confDir = tmp.path() + "/config/pipewire/pipewire.conf.d";
    QVERIFY(QDir().mkpath(confDir));
    const QString conf = confDir + "/90-huruecho-sink.conf";
    const QString ctl = writeScript(bin, "huruecho-ctl",
        QStringLiteral("#!/bin/sh\n"
                       "case \"$1\" in\n"
                       "  status)\n"
                       "    echo \"conf:     $(if [ -f '%1' ]; then echo '%1'; else echo '(none)'; fi)\"\n"
                       "    echo 'target:   dryrun.sink'\n"
                       "    echo 'input:    system'\n"
                       "    echo 'bypassed: no'\n"
                       "    ;;\n"
                       "  on)  echo 'chain enabled' > '%1'; echo 'huruecho chain enabled (target: dryrun.sink)' ;;\n"
                       "  off) rm -f '%1'; echo 'removed huruecho config' ;;\n"
                       "  sources|sinks) exit 0 ;;\n"
                       "esac\n").arg(conf));
    QVERIFY(!ctl.isEmpty());
    qputenv("HURUECHO_CTL", ctl.toUtf8());

    EchoModel eq;
    Theme theme(QStringLiteral("/nonexistent"));
    QQmlApplicationEngine engine;
    QQuickWindow *window = nullptr;
    QVERIFY2(loadWindow(eq, theme, engine, window), "Main.qml failed to load");
    QQuickItem *chain = findByName(window->contentItem(), QStringLiteral("chainButton"));
    QQuickItem *bypass = findByName(window->contentItem(), QStringLiteral("bypassButton"));
    QVERIFY2(chain && bypass, "chain/bypass buttons not found");
    QVERIFY(!bypass->property("visible").toBool());

    auto sceneRect = [](QQuickItem *it) {
        return QRectF(it->mapToScene(QPointF(0, 0)), QSizeF(it->width(), it->height()));
    };
    auto click = [window](QQuickItem *it) {
        const QPointF c = it->mapToScene(QPointF(it->width() / 2, it->height() / 2));
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, QPoint(int(c.x()), int(c.y())));
        QTest::qWait(120);
    };

    click(chain);
    QTRY_VERIFY_WITH_TIMEOUT(eq.chainOn() && !eq.chainBusy(), 8000);
    QTRY_VERIFY_WITH_TIMEOUT(bypass->property("visible").toBool(), 3000);
    QTest::qWait(150); // let the layout settle

    QVERIFY2(!sceneRect(chain).intersects(sceneRect(bypass)),
             "bypass button overlaps the chain button");

    // Chain-off must still be clickable with bypass shown.
    click(chain);
    QTRY_VERIFY_WITH_TIMEOUT(!eq.chainOn() && !eq.chainBusy(), 8000);
}

// The pickers must follow the model through the index, not through the label
// text: activate once (QML sets currentIndex as a JS assignment, which kills a
// plain `currentIndex:` binding) and then prove a later devicesChanged still
// re-syncs the widget.
void QmlWiringTests::devicePickersFollowModel()
{
    QTemporaryDir tmp;
    pinSandbox(tmp);
    qputenv("HURUECHO_CTL", "/nonexistent/huruecho-ctl");

    EchoModel eq;
    eq.demoSeed();  // seeds the pickers; no host session is queried
    Theme theme(QStringLiteral("/nonexistent"));
    QQmlApplicationEngine engine;
    QQuickWindow *window = nullptr;
    QVERIFY2(loadWindow(eq, theme, engine, window), "Main.qml failed to load");

    QQuickItem *inPicker = findByName(window->contentItem(), QStringLiteral("inputPicker"));
    QQuickItem *outPicker = findByName(window->contentItem(), QStringLiteral("outputPicker"));
    QVERIFY2(inPicker && outPicker, "device pickers not found");
    QCOMPARE(inPicker->property("count").toInt(), eq.inputLabels().size());
    QCOMPARE(outPicker->property("count").toInt(), eq.outputLabels().size());
    QCOMPARE(inPicker->property("currentIndex").toInt(), eq.inputIndex());
    QCOMPARE(outPicker->property("currentIndex").toInt(), eq.outputIndex());
    QVERIFY2(outPicker->property("count").toInt() > 0, "demo output picker is empty");

    // The write goes through JS on purpose: that is what a ComboBox does on
    // activation, and a JS assignment is what kills a `currentIndex:` binding.
    // (A C++ setProperty would not reproduce it — the test would pass either
    // way, which is exactly the trap.)
    QQmlExpression assign(engine.rootContext(), inPicker, QStringLiteral("currentIndex = 2"));
    assign.evaluate();
    QCOMPARE(inPicker->property("currentIndex").toInt(), 2);
    eq.refreshDevices();  // demo mode: re-seeds the lists and emits devicesChanged
    QCOMPARE(inPicker->property("currentIndex").toInt(), eq.inputIndex());
}

// While huruecho_tape_echo is a hururack slot (stub `hururack` answering slot
// 0), the real pickers from Main.qml must be disabled and dimmed, the rack
// hint visible, and the refresh button disabled. A stub exiting 1 leaves
// them enabled, exactly as today.
void QmlWiringTests::rackedLocksPickers()
{
    QTemporaryDir tmp;
    pinSandbox(tmp);

    const QString bin = tmp.path() + "/bin";
    QVERIFY(QDir().mkpath(bin));
    const QString rackBin = writeScript(bin, "hururack",
        "#!/bin/sh\nif [ \"$1\" = --slot-of ]; then echo 0; exit 0; fi\nexit 1\n");
    const QString rackCtl = writeScript(bin, "hururack-ctl",
        "#!/bin/sh\ncase \"$1\" in\n"
        "  status) printf 'conf: /tmp/90-hururack-sink.conf\\ntarget: dryrun.sink\\ninput: system\\nbypassed: no\\n' ;;\n"
        "  sources|sinks) exit 0 ;;\n"
        "esac\n");
    const QString ctl = writeScript(bin, "huruecho-ctl",
        "#!/bin/sh\ncase \"$1\" in\n"
        "  sources) printf 'alsa_input.pci.hw-mic\\tBuilt-in Microphone\\n' ;;\n"
        "  sinks) printf 'dryrun.sink\\tDry-run Sink\\n' ;;\n"
        "  status) printf 'conf: (none)\\ntarget: dryrun.sink\\ninput: system\\nbypassed: no\\n' ;;\n"
        "esac\n");
    QVERIFY(!rackBin.isEmpty() && !rackCtl.isEmpty() && !ctl.isEmpty());
    qputenv("HURUECHO_RACK_BIN", rackBin.toUtf8());
    qputenv("HURUECHO_RACK_CTL", rackCtl.toUtf8());
    qputenv("HURUECHO_CTL", ctl.toUtf8());

    EchoModel eq;
    Theme theme(QStringLiteral("/nonexistent"));
    QQmlApplicationEngine engine;
    QQuickWindow *window = nullptr;
    QVERIFY2(loadWindow(eq, theme, engine, window), "Main.qml failed to load");

    QQuickItem *inPicker = findByName(window->contentItem(), QStringLiteral("inputPicker"));
    QQuickItem *outPicker = findByName(window->contentItem(), QStringLiteral("outputPicker"));
    QQuickItem *refresh = findByName(window->contentItem(), QStringLiteral("devicesRefresh"));
    QQuickItem *hint = findByName(window->contentItem(), QStringLiteral("rackHint"));
    QVERIFY2(inPicker && outPicker && refresh && hint, "picker row not found");

    QTRY_VERIFY_WITH_TIMEOUT(eq.racked(), 5000);
    QTRY_VERIFY_WITH_TIMEOUT(!inPicker->property("enabled").toBool(), 3000);
    QVERIFY(!outPicker->property("enabled").toBool());
    QVERIFY(!refresh->property("enabled").toBool());
    QVERIFY(qAbs(inPicker->property("opacity").toDouble() - 0.45) < 0.01);
    QVERIFY(hint->property("visible").toBool());
    QVERIFY2(hint->property("text").toString().contains(QStringLiteral("slot 1")),
             qPrintable(hint->property("text").toString()));
    QVERIFY2(hint->property("text").toString().contains(QStringLiteral("hururack")),
             qPrintable(hint->property("text").toString()));

    QVERIFY(!writeScript(bin, "hururack", "#!/bin/sh\nexit 1\n").isEmpty());
    QTRY_VERIFY_WITH_TIMEOUT(!eq.racked(), 8000);
    QTRY_VERIFY_WITH_TIMEOUT(inPicker->property("enabled").toBool(), 3000);
    QVERIFY(outPicker->property("enabled").toBool());
    QVERIFY(refresh->property("enabled").toBool());
    QVERIFY(!hint->property("visible").toBool());
}

QTEST_MAIN(QmlWiringTests)
#include "qml_wiring_tests.moc"
