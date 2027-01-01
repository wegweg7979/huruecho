// huruecho-gui — the tape-echo window. Edits the preset, writes it to the shared
// file the LADSPA plugin reads, and shows the spectrum the plugin publishes.
//
//   huruecho-gui              the window (raises the running one)
//   huruecho-gui --shot FILE  render the window offscreen to FILE and exit
//   huruecho-gui --demo       (with --shot) seed a synthetic spectrum
//   huruecho-gui --status     one line of state
#include <QCoreApplication>
#include <QGuiApplication>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QTextStream>
#include <QTimer>

#include <unistd.h>

#include "echomodel.h"
#include "theme.h"
#include "huruecho_shared.h"

namespace {

struct Options {
    QString shotPath;
    bool demo = false;
    bool status = false;
    bool help = false;
    bool version = false;
    bool unknown = false;
};

Options parseOptions(int argc, char *argv[])
{
    Options o;
    for (int i = 1; i < argc; ++i) {
        const QString a = QString::fromLocal8Bit(argv[i]);
        if (a == QLatin1String("--shot") && i + 1 < argc) o.shotPath = QString::fromLocal8Bit(argv[++i]);
        else if (a == QLatin1String("--demo")) o.demo = true;
        else if (a == QLatin1String("--status")) o.status = true;
        else if (a == QLatin1String("--help") || a == QLatin1String("-h")) o.help = true;
        else if (a == QLatin1String("--version")) o.version = true;
        else o.unknown = true;
    }
    return o;
}

void printUsage()
{
    QTextStream out(stdout);
    out << "Usage: huruecho-gui [options]\n\n"
           "  (no options)     the window\n"
           "  --status         one line: preset, mode, chain state, shared path\n"
           "  --shot FILE      render the window offscreen to FILE and exit\n"
           "  --demo           (with --shot) seed a synthetic spectrum\n"
           "  --help, --version\n";
    out.flush();
}

QString instanceSocketPath()
{
    const QString runtime = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (runtime.isEmpty()) return {};
    return runtime + QStringLiteral("/huruecho-gui-%1.sock").arg(QString::number(::getuid()));
}

bool raiseRunningInstance(const QString &path)
{
    QLocalSocket socket;
    socket.connectToServer(path);
    if (!socket.waitForConnected(300)) return false;
    socket.write("raise\n");
    socket.flush();
    socket.waitForBytesWritten(300);
    socket.disconnectFromServer();
    return true;
}

bool sharedRunning(const QString &path)
{
    if (path.isEmpty()) return false;
    HeShared *sh = he_shared_open(path.toLocal8Bit().constData(), 0);
    if (!sh) return false;
    const bool running = sh->running != 0;
    he_shared_close(sh);
    return running;
}

}  // namespace

int main(int argc, char *argv[])
{
    const Options options = parseOptions(argc, argv);
    if (options.help || options.unknown) {
        QCoreApplication app(argc, argv);
        if (options.unknown) QTextStream(stderr) << "huruecho-gui: unknown argument\n";
        QTextStream(stderr).flush();
        printUsage();
        return options.unknown ? 2 : 0;
    }
    if (options.version) {
        QCoreApplication app(argc, argv);
        QTextStream(stdout) << "huruecho-gui " << HURUECHO_GUI_VERSION << '\n';
        return 0;
    }
    if (options.status) {
        QCoreApplication app(argc, argv);
        EchoModel eq;
        // Synchronous read of the shared file: --status must not depend on
        // the model's async meter poll having run before exit.
        const bool live = sharedRunning(eq.sharedPath()) || eq.pluginRunning();
        QTextStream out(stdout);
        out << (eq.presetName().isEmpty() ? "custom" : eq.presetName())
            << " · mode " << eq.modeName()
            << " · chain " << (live ? "live" : "idle") << " · shared " << eq.sharedPath() << '\n';
        out.flush();
        return 0;
    }

    QGuiApplication app(argc, argv);
    QGuiApplication::setApplicationName(QStringLiteral("huruecho-gui"));
    QGuiApplication::setApplicationVersion(QStringLiteral(HURUECHO_GUI_VERSION));
    app.setDesktopFileName(QStringLiteral("huruecho-gui"));

    const QString socketPath = instanceSocketPath();
    QLocalServer server;
    if (options.shotPath.isEmpty() && !socketPath.isEmpty()) {
        if (server.listen(socketPath)) {
            QObject::connect(&server, &QLocalServer::newConnection, &app, [&server, &app]() {
                while (QLocalSocket *socket = server.nextPendingConnection()) {
                    QObject::connect(socket, &QLocalSocket::disconnected, socket, &QLocalSocket::deleteLater);
                    QObject::connect(socket, &QLocalSocket::readyRead, socket, [&app, socket]() {
                        socket->readAll();
                        socket->disconnectFromServer();
                        for (QObject *root : app.topLevelWindows()) {
                            if (auto *w = qobject_cast<QQuickWindow *>(root)) {
                                w->show(); w->raise(); w->requestActivate();
                            }
                        }
                    });
                }
            });
        } else if (raiseRunningInstance(socketPath)) {
            return 0;
        } else {
            QLocalServer::removeServer(socketPath);
            server.listen(socketPath);
        }
    }

    Theme theme;
    EchoModel eq;
    if (options.demo) eq.demoSeed();

    QQmlApplicationEngine engine;
    QObject::connect(&engine, &QQmlApplicationEngine::warnings, &app,
                     [](const QList<QQmlError> &warnings) {
                         for (const QQmlError &w : warnings)
                             QTextStream(stderr) << "qml: " << w.toString() << '\n';
                     });
    engine.rootContext()->setContextProperty(QStringLiteral("theme"), &theme);
    engine.rootContext()->setContextProperty(QStringLiteral("echo"), &eq);
    engine.loadFromModule("HuruEcho", "Main");
    if (engine.rootObjects().isEmpty()) {
        QTextStream(stderr) << "error: the window failed to load (see the QML errors above)\n";
        return 1;
    }

    if (!options.shotPath.isEmpty()) {
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
        window->setVisible(true);
        QTimer::singleShot(1400, &app, [window, shot = options.shotPath]() {
            const bool saved = window->grabWindow().save(shot);
            QTextStream(stderr) << (saved ? "saved " : "could not save ") << shot << '\n';
            QGuiApplication::quit();
        });
    }
    return app.exec();
}
