#include "main_window.h"
#include "appearance.h"
#include <QApplication>
#include <QMenuBar>

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    app.setOrganizationName("LU-Rebuilt");
    app.setApplicationName("lxfml_viewer");

    qt_common::applyAppearance();  // before the window is made
    lxfml_viewer::MainWindow window;
    qt_common::addAppearanceMenu(window.menuBar());
    window.show();

    // Open file from command line argument
    if (argc > 1) {
        window.openFile(QString::fromUtf8(argv[1]));
    }

    return app.exec();
}
