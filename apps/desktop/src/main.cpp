#include "desktop_style.h"
#include "desktop_window.h"

#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QFontDatabase>
#include <QLibraryInfo>

#ifdef Q_OS_WIN
#include <windows.h>
#include <array>
#endif

namespace {
void discardQtMessages(QtMsgType, const QMessageLogContext &, const QString &) {}
}

int main(int argc, char *argv[]) {
    QCoreApplication::setAttribute(Qt::AA_DisableSessionManager);
#ifdef Q_OS_WIN
    // Qt's WinMain can pass a lossy argv[0]. Never fall back to a developer kit or the CWD.
    std::array<wchar_t, 32768> executable;
    const DWORD length = GetModuleFileNameW(nullptr, executable.data(), executable.size());
    if (!length || length >= executable.size()
        || !SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32))
        return 1;
    const QDir directory = QFileInfo(QString::fromWCharArray(executable.data(), length)).absoluteDir();
    if (!directory.exists(QStringLiteral("platforms/qwindows.dll")))
        return 1;
    qunsetenv("QT_PLUGIN_PATH");
    qunsetenv("QT_QPA_PLATFORM_PLUGIN_PATH");
    qputenv("QT_QPA_PLATFORM", "windows");
    // This GUI has no command line. Don't let Qt parse -platformpluginpath or -plugin.
    if (argc > 1) {
        argc = 1;
        argv[1] = nullptr;
    }
    QCoreApplication::setLibraryPaths({directory.absolutePath()});
#else
    const QDir executableDirectory(QFileInfo(QString::fromLocal8Bit(argv[0])).absolutePath());
    const QString bundledPlugins = executableDirectory.absoluteFilePath(QStringLiteral("../PlugIns"));
    QCoreApplication::setLibraryPaths({QFileInfo::exists(bundledPlugins)
                                           ? QDir::cleanPath(bundledPlugins)
                                           : QLibraryInfo::path(QLibraryInfo::PluginsPath)});
#endif
    qInstallMessageHandler(discardQtMessages);

    QApplication app(argc, argv);
    DesktopStyle::configureApplication();
    app.setApplicationName(QStringLiteral("Safeparts"));
    app.setOrganizationName(QStringLiteral("Safeparts"));
    app.setQuitOnLastWindowClosed(true);
    app.setFont(QFontDatabase::systemFont(QFontDatabase::GeneralFont));

    DesktopWindow window;
    window.show();
    return app.exec();
}
