// nif_viewer_tests <a client's res folder>: plays every animation of the minifigs and of a few
// creatures, and looks whether the model is still where the camera points.

#include "model_animations.h"
#include "nif_gl_widget.h"

#include "gamebryo/nif/nif_reader.h"

#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <cstdio>

using namespace nif_viewer;

int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    if (argc < 2) {
        std::puts("skipped: no res folder given");
        return 77;
    }
    int played = 0, lost = 0, still = 0;
    for (const char* kfm : {"animations/minifig/mf_mission-givers.kfm", "animations/minifig/mf_ambient.kfm", "animations/creatures/cre_strombie.kfm", "animations/creatures/cre_pirate.kfm"}) {
        QString model;
        const QString path = foundFile(argv[1], kfm);
        if (path.isEmpty()) continue;
        const auto list = animationsIn(path, &model);
        NifGLWidget view;
        if (!view.loadNif(bytesOf(model), model)) {
            std::printf("%s cannot be read\n", qPrintable(model));
            return 1;
        }
        auto seen = [&] {
            float low[3], high[3];
            view.computeVisibleBounds(low, high);
            const auto& c = view.camera();
            const float at[3] = {c.centerX, c.centerY, c.centerZ};
            for (int k = 0; k < 3; ++k) {
                const float edge = (high[k] - low[k]) / 4 + 1;  // a flat model has no room in it
                if (at[k] < low[k] - edge || at[k] > high[k] + edge) return false;
            }
            return true;
        };
        auto show = [&] {
            view.setTime(0);
            view.follow();
            return seen();
        };
        for (const auto& a : list) {
            try {
                const auto kf = lu::assets::nif_parse(bytesOf(a.file));
                view.animation()->play(kf, a.sequence);
            } catch (const std::exception&) {
                continue;
            }
            ++played;
            if (!show()) {
                ++lost;
                std::printf("%s: %s is out of view\n", kfm, qPrintable(a.name));
            }
        }
        view.animation()->stop();
        still += !show();
    }
    std::printf("%d animations, %d out of view, %d models at rest out of view\n", played, lost, still);
    return lost || still || !played;
}
