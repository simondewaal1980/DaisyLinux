// Qt WebEngine (Qt 6.8) initialiseert zijn gedeelde OpenGL-context vanuit een
// QML-type-loaderthread wanneer de QtWebEngine-QML-plugin voor het eerst wordt
// geladen. Zonder gedeelde context vóór QGuiApplication crasht dat met
// "QtWebEngineQuick::initialize() must be called from the Qt gui thread."
// Qt::AA_ShareOpenGLContexts heeft volgens Qt hetzelfde effect als
// QtWebEngineQuick::initialize() vóór het aanmaken van QGuiApplication.

#include <QtCore/QCoreApplication>
#include <QtCore/Qt>

extern "C" void daisy_enable_shared_gl_context()
{
    QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts);
}
