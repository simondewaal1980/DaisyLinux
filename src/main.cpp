#include "audio/qaudio_output.h"
#include "ui/main_window.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QIcon>
#include <QTimer>

int main(int argc, char **argv)
{
    // Must be set before Qt Multimedia initialises its Linux audio backend.
    daisy::configureLinuxAudioBackend();
    QApplication::setApplicationName(QStringLiteral("daisyplayer"));
    QApplication::setOrganizationName(QStringLiteral("DaisyLinux"));
    QApplication::setOrganizationDomain(QStringLiteral("daisylinux.local"));
    QApplication::setApplicationDisplayName(QStringLiteral("DaisyLinux"));
    QApplication::setApplicationVersion(QStringLiteral(DAISY_VERSION));
    QApplication app(argc, argv);

    QCommandLineParser parser;
    parser.setApplicationDescription(
        QStringLiteral("DaisyLinux — toegankelijke offline DAISY 2.02-speler voor Linux."));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument(
        QStringLiteral("paden"),
        QStringLiteral("DAISY 2.02-mappen of ZIP-bestanden om te importeren."),
        QStringLiteral("[paden...]"));
    parser.process(app);

    daisy::MainWindow window;
    window.show();

    const QStringList paths = parser.positionalArguments();
    if (!paths.isEmpty()) {
        QTimer::singleShot(0, &window, [&window, paths]() {
            for (const QString &path : paths)
                window.importPath(path);
        });
    }
    return app.exec();
}
