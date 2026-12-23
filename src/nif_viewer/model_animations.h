#pragma once
// model_animations.h — finds the .kf animations of a model, by the .kfm files of the client.

#include <QString>
#include <QStringList>

#include <cstdint>
#include <map>
#include <vector>

namespace nif_viewer {

struct ModelAnimation {
    QString name, file;
    size_t sequence = 0;  // in the file
};

// A path as a file of the client writes it, whatever its slashes and case. Empty: not there.
QString foundFile(const QString& folder, QString path);
std::vector<uint8_t> bytesOf(const QString& path);  // empty if it cannot be read

// Those a .kfm lists. model: the .nif it is for. Throws for a broken file.
std::vector<ModelAnimation> animationsIn(const QString& kfm, QString* model = nullptr);

// Remembers which .kfm files a res folder has.
class AnimationFinder {
public:
    // Those of every .kfm in the model's res folder that names it.
    std::vector<ModelAnimation> animationsFor(const QString& model);

private:
    std::map<QString, QStringList> kfms_;
};

} // namespace nif_viewer
