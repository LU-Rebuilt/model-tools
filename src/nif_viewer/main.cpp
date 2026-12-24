#include "main_window.h"
#include "appearance.h"

#include <QApplication>
#include <QMenuBar>
#include <QSurfaceFormat>

int main(int argc, char* argv[])
{
    // Request an OpenGL compatibility profile for legacy fixed-function GL.
    QSurfaceFormat fmt;
    fmt.setDepthBufferSize(24);
    fmt.setSamples(4);
    fmt.setProfile(QSurfaceFormat::CompatibilityProfile);
    fmt.setVersion(2, 1);
    QSurfaceFormat::setDefaultFormat(fmt);

    QApplication app(argc, argv);
    app.setOrganizationName("LU-Rebuilt");
    app.setApplicationName("NifViewer");

    qt_common::applyAppearance();  // before the window is made
    MainWindow window;
    qt_common::addAppearanceMenu(window.menuBar());
    window.show();

    // If a file path was passed as argument, open it immediately.
    // nif_viewer file [animation.kf] [--screenshot out.png [seconds]]: the second saves the window and ends
    const QStringList args = app.arguments().mid(1);
    if (!args.isEmpty()) window.openFile(args[0]);
    if (args.size() > 1 && !args[1].startsWith("--")) window.openAnimation(args[1]);
    if (const auto at = args.indexOf("--screenshot"); at >= 0 && at + 1 < args.size()) {
        window.view()->setPlaying(false);
        window.view()->setTime(at + 2 < args.size() ? args[at + 2].toFloat() : 0.0f);
        app.processEvents();
        const QImage view = window.view()->grabFramebuffer();
        return view.save(args[at + 1]) ? 0 : 1;
    }

    return app.exec();
}
