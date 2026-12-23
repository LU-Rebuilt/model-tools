#include "model_animations.h"

#include "gamebryo/kfm/kfm_reader.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <algorithm>

namespace nif_viewer {

// A path as a file writes it, whatever its slashes and case
QString foundFile(const QString& folder, QString path) {
    QString at = folder;
    for (const QString& part : path.replace('\\', '/').split('/', Qt::SkipEmptyParts)) {
        if (part == ".") continue;
        if (part == "..") {
            at = QFileInfo(at).absolutePath();
            continue;
        }
        QString next = QDir(at).filePath(part);
        if (!QFileInfo::exists(next)) {
            next.clear();
            for (const QString& e : QDir(at).entryList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot))
                if (e.compare(part, Qt::CaseInsensitive) == 0) next = QDir(at).filePath(e);
        }
        if (next.isEmpty()) return {};
        at = next;
    }
    return at;
}

std::vector<uint8_t> bytesOf(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    const QByteArray b = f.readAll();
    return {b.begin(), b.end()};
}

std::vector<ModelAnimation> animationsIn(const QString& kfm, QString* model) {
    std::vector<ModelAnimation> list;
    const auto file = lu::assets::kfm_parse(bytesOf(kfm));
    const QString folder = QFileInfo(kfm).absolutePath();
    if (model) *model = foundFile(folder, QString::fromStdString(file.model_path));
    for (const auto& s : file.sequences) {
        const QString kf = foundFile(folder, QString::fromStdString(s.kf_filename));
        const QString name = QFileInfo(QString::fromStdString(s.kf_filename).replace('\\', '/')).completeBaseName();
        if (!kf.isEmpty()) list.push_back({QString("%1  (%2)").arg(name).arg(s.id), kf, s.anim_index});
    }
    return list;
}

std::vector<ModelAnimation> AnimationFinder::animationsFor(const QString& model) {
    std::vector<ModelAnimation> list;
    QDir res = QFileInfo(model).absoluteDir();
    while (res.dirName().compare("res", Qt::CaseInsensitive) != 0)
        if (!res.cdUp()) return list;
    const auto [known, added] = kfms_.try_emplace(res.path());
    if (added)
        for (QDirIterator i(foundFile(res.path(), "animations"), {"*.kfm"}, QDir::Files, QDirIterator::Subdirectories); i.hasNext();) known->second << i.next();
    const QString name = QFileInfo(model).fileName();
    for (const QString& kfm : known->second) {
        const auto bytes = bytesOf(kfm);
        if (!QByteArray(reinterpret_cast<const char*>(bytes.data()), static_cast<qsizetype>(std::min<size_t>(bytes.size(), 400))).contains(name.toUtf8()) &&
            !QString::fromLatin1(reinterpret_cast<const char*>(bytes.data()), static_cast<qsizetype>(std::min<size_t>(bytes.size(), 400))).contains(name, Qt::CaseInsensitive))
            continue;
        try {
            QString of;
            auto found = animationsIn(kfm, &of);
            if (QFileInfo(of) == QFileInfo(model)) list.insert(list.end(), found.begin(), found.end());
        } catch (const std::exception&) {}
    }
    return list;
}

} // namespace nif_viewer
