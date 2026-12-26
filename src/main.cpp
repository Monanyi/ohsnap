#include "App.h"
#include "settings/Settings.h"

#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMessageBox>
#include <QMutex>
#include <QPixmapCache>
#include <QTextStream>
#include <QTimer>

#include <windows.h>

namespace {

QFile *g_logFile = nullptr;
QMutex g_logMutex;

void writeLog(QtMsgType type, const QMessageLogContext &, const QString &message)
{
    static const char *const kLevels[] = {"debug", "warning", "critical", "fatal", "info"};
    // Qt may log from its own threads too. Every line goes to disk at once, so the
    // log is complete even when the process dies right after (a fatal message aborts).
    const QMutexLocker lock(&g_logMutex);
    QTextStream out(g_logFile);
    out << QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz"))
        << " [" << kLevels[type] << "] " << message << '\n';
    out.flush();
    g_logFile->flush();
}

} // namespace

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("ohsnap"));
    QApplication::setApplicationVersion(QStringLiteral(OHSNAP_VERSION));
    QApplication::setOrganizationName(QStringLiteral("ohsnap"));
    QApplication::setQuitOnLastWindowClosed(false);
    // Qt's style keeps drawn pieces in a 10 MB cache by default; every new panel adds
    // some until it is full. ohsnap stays in memory all day, so keep that small.
    QPixmapCache::setCacheLimit(2 * 1024);  // KB

    const QStringList args = QApplication::arguments();

    // --log writes ohsnap.log (the GUI build has no console) next to ohsnap.ini: beside
    // the executable, or in the user's app data folder when that one is read-only.
    static QFile logFile;
    if (args.contains(QStringLiteral("--log"))) {
        logFile.setFileName(QFileInfo(Settings::instance().filePath()).dir().filePath(QStringLiteral("ohsnap.log")));
        if (logFile.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
            g_logFile = &logFile;
            qInstallMessageHandler(writeLog);
        }
    }

    // A second copy could not get the hotkey anyway, so keep a single instance.
    HANDLE instanceMutex = CreateMutexW(nullptr, FALSE, L"Local\\ohsnap.instance");
    if (instanceMutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        QMessageBox::information(nullptr, QStringLiteral("ohsnap"),
                                 QObject::tr("ohsnap 已经在运行了，图标在任务栏右下角的托盘区。"));
        CloseHandle(instanceMutex);
        return 0;
    }

    App ohsnap;
    qInfo() << "ohsnap started" << QApplication::applicationVersion();

    // --capture-now and --show-settings open those right away (handy while developing).
    if (args.contains(QStringLiteral("--capture-now")))
        QTimer::singleShot(0, &ohsnap, &App::startCapture);
    if (args.contains(QStringLiteral("--show-settings")))
        QTimer::singleShot(0, &ohsnap, &App::showSettings);

    const int exitCode = QApplication::exec();
    if (instanceMutex)
        CloseHandle(instanceMutex);
    return exitCode;
}
