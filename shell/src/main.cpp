#include "mainwindow.h"
#include "hostprocess.h"
#include "theme.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QFile>
#include <QIcon>
#include <QSettings>
#include <QTextStream>
#include <QTimer>

int main(int argc, char *argv[]) {
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("wide.print.book"));
    QApplication::setOrganizationName(QStringLiteral("wide.print.book"));
    QApplication::setApplicationVersion(QStringLiteral("0.2.0"));
    QApplication::setWindowIcon(QIcon(QStringLiteral(":/app.ico"))); // window, taskbar and dialog icon (assets/app.ico)
    Theme::apply(app, true);

    QCommandLineParser parser;
    parser.setApplicationDescription(
        QStringLiteral("wide.print.book desktop shell (Qt 6) — inspect, spell-check, validate, reformat and print EPUB books"));
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption bookOption(
        QStringLiteral("book"), QStringLiteral("Open an EPUB file on start."), QStringLiteral("file"));
    const QCommandLineOption hostOption(
        QStringLiteral("host"), QStringLiteral("Path to wide.print.book.cli.exe (defaults to the copy next to the app, a nearby cargo build or WPB_EXE)."),
        QStringLiteral("path"));
    const QCommandLineOption themeOption(
        QStringLiteral("theme"), QStringLiteral("Start with the dark or light theme (default: dark)."),
        QStringLiteral("dark|light"), QStringLiteral("dark"));
    const QCommandLineOption smokeOption(
        QStringLiteral("smoke"), QStringLiteral("Run a scripted UI smoke test and save a window screenshot."),
        QStringLiteral("png"));
    const QCommandLineOption smokeTabsOption(
        QStringLiteral("smoke-tabs"), QStringLiteral("With --smoke, also save screenshots of the other tabs."));
    parser.addOption(bookOption);
    parser.addOption(hostOption);
    parser.addOption(themeOption);
    parser.addOption(smokeOption);
    parser.addOption(smokeTabsOption);
    parser.process(app);
    const QString theme = parser.value(themeOption).trimmed().toLower();
    if (!theme.isEmpty() && theme != QStringLiteral("dark") && theme != QStringLiteral("light")) {
        QTextStream(stderr) << "wide.print.book: --theme must be dark or light\n";
        return 2;
    }

    if (parser.isSet(smokeOption)) {
        // Smoke runs use a throw-away INI file in the temp folder: they never read or change the
        // settings a real session saved in the registry.
        QSettings::setDefaultFormat(QSettings::IniFormat);
        const QString settingsDir = QDir::temp().filePath(QStringLiteral("wpb-smoke-settings"));
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settingsDir);
        QFile::remove(settingsDir + QStringLiteral("/wide.print.book/wide.print.book.ini")); // fresh defaults every run
    }

    MainWindow window;
    window.setHostPath(parser.isSet(hostOption) ? parser.value(hostOption) : HostProcess::defaultHostPath());
    window.setSmokeMode(parser.isSet(smokeOption));
    window.setSmokeTabs(parser.isSet(smokeTabsOption));
    if (theme == QStringLiteral("light")) window.setThemeDark(false);

    if (parser.isSet(bookOption)) {
        QString error;
        if (!window.openBook(parser.value(bookOption), &error)) {
            QTextStream(stderr) << "wide.print.book: " << error << "\n";
            return 2;
        }
    }

    window.show();
    if (parser.isSet(smokeOption)) {
        const QString png = parser.value(smokeOption);
        QTimer::singleShot(250, &window, [&window, &app, png] {
            const bool ok = window.runSmoke(png);
            app.exit(ok ? 0 : 1);
        });
    }
    return app.exec();
}
