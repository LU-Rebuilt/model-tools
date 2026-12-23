#include "main_window.h"

#include "gamebryo/kfm/kfm_reader.h"
#include "havok/converters/nif_to_hkx.h"

#include <QDir>
#include <QDirIterator>
#include <QMenuBar>
#include <QDockWidget>
#include <QStatusBar>
#include "file_browser.h"

#include <QMessageBox>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <algorithm>
#include <functional>

MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent)
{
    setWindowTitle("NIF Viewer");
    resize(1024, 768);

    gl_widget_ = new nif_viewer::NifGLWidget(this);
    setCentralWidget(gl_widget_);

    // Menu bar
    auto* file_menu = menuBar()->addMenu("&File");

    auto* open_action = file_menu->addAction("&Open...");
    open_action->setShortcut(QKeySequence::Open);
    connect(open_action, &QAction::triggered, this, &MainWindow::onFileOpen);

    file_menu->addAction("Open &Animation...", QKeySequence("Ctrl+Shift+O"), this, [this] {
        if (!hasNif_) return;
        const QString path = qt_common::FileBrowserDialog::getOpenFileName(this, "Open an animation for this model",
            QFileInfo(currentFilePath_).absolutePath(), "Animations (*.kf)");
        if (!path.isEmpty()) openAnimation(path);
    });

    file_menu->addSeparator();

    file_menu->addAction("&Generate HKX", QKeySequence("Ctrl+G"),
                         this, &MainWindow::onGenerateHkx);

    file_menu->addAction("&Save HKX...", QKeySequence("Ctrl+Shift+S"),
                         this, &MainWindow::onSaveHkx);

    file_menu->addSeparator();

    auto* quit_action = file_menu->addAction("&Quit");
    quit_action->setShortcut(QKeySequence::Quit);
    connect(quit_action, &QAction::triggered, this, &QMainWindow::close);

    // View menu
    auto* view_menu = menuBar()->addMenu("&View");

    auto* showNifAct = view_menu->addAction("Show &NIF Mesh");
    showNifAct->setCheckable(true);
    showNifAct->setChecked(true);
    connect(showNifAct, &QAction::toggled, [this](bool c) {
        gl_widget_->showNif = c; gl_widget_->update(); });

    auto* showHkxAct = view_menu->addAction("Show &HKX Collision");
    showHkxAct->setCheckable(true);
    showHkxAct->setChecked(true);
    connect(showHkxAct, &QAction::toggled, [this](bool c) {
        gl_widget_->showHkx = c; gl_widget_->update(); });

    view_menu->addSeparator();

    auto* showColorsAct = view_menu->addAction("Show &Textures and Colors");
    showColorsAct->setCheckable(true);
    showColorsAct->setChecked(true);
    connect(showColorsAct, &QAction::toggled, [this](bool c) {
        gl_widget_->showColors = c; gl_widget_->update(); });

    auto* showWireAct = view_menu->addAction("Show &Wireframe");
    showWireAct->setCheckable(true);
    showWireAct->setChecked(false);
    connect(showWireAct, &QAction::toggled, [this](bool c) {
        gl_widget_->showWireframe = c; gl_widget_->update(); });

    // Tree dock
    auto* treeDock = new QDockWidget("NIF Structure", this);
    tree_ = new QTreeWidget;
    tree_->setHeaderLabels({"Name", "Details"});
    tree_->setColumnWidth(0, 200);
    tree_->setAlternatingRowColors(true);
    treeDock->setObjectName("NifStructure");
    treeDock->setWidget(tree_);
    addDockWidget(Qt::RightDockWidgetArea, treeDock);

    connect(tree_, &QTreeWidget::currentItemChanged, this, [this]() { onTreeItemSelected(); });

    // Animations
    anim_bar_ = new QToolBar("Animation");
    anim_bar_->setObjectName("Animation");
    play_ = new QPushButton("Play");
    play_->setCheckable(true);
    play_->setShortcut(Qt::Key_Space);
    sequences_ = new QComboBox;
    sequences_->setMinimumWidth(220);
    time_ = new QSlider(Qt::Horizontal);
    anim_label_ = new QLabel;
    anim_bar_->addWidget(sequences_);
    anim_bar_->addWidget(play_);
    anim_bar_->addWidget(time_);
    anim_bar_->addWidget(anim_label_);
    addToolBar(Qt::BottomToolBarArea, anim_bar_);
    anim_bar_->hide();
    connect(sequences_, &QComboBox::activated, this, &MainWindow::playAnimation);
    connect(play_, &QPushButton::toggled, this, [this](bool on) {
        play_->setText(on ? "Stop" : "Play");
        gl_widget_->setPlaying(on);
    });
    connect(time_, &QSlider::sliderMoved, this, [this](int ms) {
        play_->setChecked(false);
        gl_widget_->setTime(static_cast<float>(ms) / 1000.0f);
    });
    connect(gl_widget_, &nif_viewer::NifGLWidget::timeChanged, this, [this](float seconds) {
        const int round = time_->maximum();
        if (!time_->isSliderDown()) time_->setValue(round > 0 ? static_cast<int>(seconds * 1000.0f) % round : 0);
    });

    // Status bar
    status_label_ = new QLabel("No file loaded");
    statusBar()->addPermanentWidget(status_label_);

    connect(gl_widget_, &nif_viewer::NifGLWidget::fileLoaded,
            this, &MainWindow::onFileLoaded);
}

// A path as a file writes it, whatever its slashes and case
static QString foundFile(const QString& folder, QString path) {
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

static std::vector<uint8_t> bytesOf(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    const QByteArray b = f.readAll();
    return {b.begin(), b.end()};
}

std::vector<MainWindow::Animation> MainWindow::animationsIn(const QString& kfm, QString* model) {
    std::vector<Animation> list;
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

std::vector<MainWindow::Animation> MainWindow::animationsFor(const QString& model) {
    std::vector<Animation> list;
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

void MainWindow::fillAnimations(std::vector<Animation> list, const QString& chosen) {
    animations_ = std::move(list);
    std::stable_sort(animations_.begin(), animations_.end(), [](const Animation& a, const Animation& b) { return a.name.compare(b.name, Qt::CaseInsensitive) < 0; });
    sequences_->clear();
    const auto* own = gl_widget_->animation();
    sequences_->addItem(own && own->animated() ? "The model's own animation" : "Standing still");
    int row = 0;
    for (const auto& a : animations_) {
        sequences_->addItem(a.name);
        if (a.file == chosen) row = sequences_->count() - 1;
    }
    anim_bar_->setVisible(own && (own->animated() || !animations_.empty()));
    sequences_->setCurrentIndex(row);
    playAnimation(row);
}

void MainWindow::playAnimation(int row) {
    auto* a = gl_widget_->animation();
    if (!a) return;
    play_->setChecked(false);
    a->stop();
    QStringList text;
    if (row > 0 && row <= static_cast<int>(animations_.size())) {
        const auto& chosen = animations_[static_cast<size_t>(row) - 1];
        try {
            const auto missing = a->play(lu::assets::nif_parse(bytesOf(chosen.file)), chosen.sequence);
            if (!missing.empty()) text << QString("%1 parts are not in this model").arg(missing.size());
        } catch (const std::exception& e) {
            text << QString("can't be played: %1").arg(e.what());
        }
    } else {
        for (const auto& [kind, n] : a->kinds()) text << QString("%1 %2").arg(n).arg(QString::fromStdString(kind));
        if (!a->left_out().empty()) text << QString("not played: %1").arg(QString::fromStdString(a->left_out().front()));
    }
    if (a->length() > 0) text.prepend(QString("%1 s").arg(static_cast<double>(a->length()), 0, 'f', 2));
    anim_label_->setText(" " + text.join(", "));
    time_->setRange(0, std::max(1, static_cast<int>(a->length() * 1000.0f)));
    gl_widget_->setTime(0);
    play_->setEnabled(a->length() > 0);
    play_->setChecked(a->length() > 0);
}

bool MainWindow::openAnimation(const QString& path) {
    try {
        const auto kf = lu::assets::nif_parse(bytesOf(path));
        auto list = animations_;
        std::erase_if(list, [&](const Animation& a) { return a.file == path; });
        for (size_t i = 0; i < kf.sequences.size(); ++i) list.push_back({QString::fromStdString(kf.sequences[i].name), path, i});
        if (kf.sequences.empty()) throw std::runtime_error("There is no animation in it.");
        fillAnimations(std::move(list), path);
        return true;
    } catch (const std::exception& e) {
        QMessageBox::warning(this, "Error", QString("Could not open %1:\n%2").arg(path, e.what()));
        return false;
    }
}

bool MainWindow::openFile(const QString& path)
{
    if (path.endsWith(".kfm", Qt::CaseInsensitive)) {
        QString model;
        std::vector<Animation> list;
        try {
            list = animationsIn(path, &model);
        } catch (const std::exception& e) {
            QMessageBox::warning(this, "Error", QString("Could not read %1:\n%2").arg(path, e.what()));
            return false;
        }
        if (model.isEmpty()) {
            QMessageBox::warning(this, "Error", "The model of this .kfm is not there.");
            return false;
        }
        if (!openFile(model)) return false;
        fillAnimations(std::move(list));
        return true;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        QMessageBox::warning(this, "Error",
            QString("Could not open file:\n%1").arg(path));
        return false;
    }

    QByteArray raw = file.readAll();
    std::vector<uint8_t> data(raw.begin(), raw.end());

    // Parse NIF and keep it for HKX generation
    try {
        currentNif_ = lu::assets::nif_parse(
            std::span<const uint8_t>(data.data(), data.size()));
        currentFilePath_ = path;
        hasNif_ = true;
    } catch (...) {
        hasNif_ = false;
    }

    if (!gl_widget_->loadNif(data, path)) {
        QMessageBox::warning(this, "Error",
            QString("Failed to parse NIF file:\n%1").arg(path));
        status_label_->setText("Parse error");
        hasNif_ = false;
        return false;
    }

    QFileInfo fi(path);
    setWindowTitle(QString("NIF Viewer - %1").arg(fi.fileName()));
    if (hasNif_) buildTree();
    fillAnimations(animationsFor(path));
    if (const auto missing = gl_widget_->missingTextures(); !missing.isEmpty())
        statusBar()->showMessage("Textures not found: " + missing.join(", "), 15000);
    return true;
}

void MainWindow::onFileOpen()
{
    QSettings settings;
    QString lastDir = settings.value("last_open_dir").toString();

    QString path = qt_common::FileBrowserDialog::getOpenFileName(this,
        "Open NIF File", lastDir,
        "NIF Files (*.nif *.kf *.kfm);;All Files (*)");

    if (!path.isEmpty()) {
        settings.setValue("last_open_dir",
            QFileInfo(path).absolutePath());
        openFile(path);
    }
}

void MainWindow::onFileLoaded(uint32_t blocks, uint32_t vertices, uint32_t triangles)
{
    status_label_->setText(
        QString("Blocks: %1 | Vertices: %2 | Triangles: %3")
            .arg(blocks).arg(vertices).arg(triangles));
}

void MainWindow::onGenerateHkx()
{
    if (!hasNif_) {
        QMessageBox::warning(this, "No NIF", "Load a NIF file first.");
        return;
    }

    auto result = Hkx::convertNifToHkx(currentNif_);
    if (!result.success) {
        QMessageBox::warning(this, "Error",
            QString("Failed to generate HKX:\n%1")
                .arg(QString::fromStdString(result.error)));
        return;
    }

    // Display in viewport as overlay
    gl_widget_->loadHkxOverlay(result);

    // Count geometry
    int totalTris = 0;
    for (auto& pd : result.physicsData)
        for (auto& sys : pd.systems)
            for (auto& rb : sys.rigidBodies) {
                std::function<void(const Hkx::ShapeInfo&)> count;
                count = [&](const Hkx::ShapeInfo& s) {
                    totalTris += static_cast<int>(s.triangles.size());
                    for (auto& c : s.children) count(c);
                };
                count(rb.shape);
            }

    statusBar()->showMessage(
        QString("HKX generated: %1 collision triangles — toggle View > Show HKX/NIF to compare")
            .arg(totalTris), 10000);
}

void MainWindow::onSaveHkx()
{
    if (!hasNif_) {
        QMessageBox::warning(this, "No NIF", "Load a NIF file first.");
        return;
    }

    QFileInfo fi(currentFilePath_);
    QString defaultName = fi.absolutePath() + "/" + fi.completeBaseName() + ".hkx";

    QString path = qt_common::FileBrowserDialog::getSaveFileName(this,
        "Save HKX File", defaultName,
        "Havok Files (*.hkx);;All Files (*)");

    if (path.isEmpty()) return;
    if (!path.endsWith(".hkx", Qt::CaseInsensitive))
        path += ".hkx";

    if (Hkx::writeNifAsHkx(currentNif_, path.toStdString())) {
        statusBar()->showMessage(QString("Saved: %1").arg(path), 5000);
    } else {
        QMessageBox::warning(this, "Error", "Failed to write HKX file.");
    }
}

void MainWindow::buildTree() {
    buildingTree_ = true;
    tree_->clear();
    const auto& nif = currentNif_;

    // File info
    auto* fileItem = new QTreeWidgetItem(tree_);
    fileItem->setText(0, "NIF File");
    fileItem->setText(1, QString("v%1 | %2 blocks | user=%3")
        .arg(nif.version, 0, 16).arg(nif.num_blocks)
        .arg(nif.user_version));
    fileItem->setExpanded(true);

    // Block types summary
    if (!nif.block_types.empty()) {
        auto* btRoot = new QTreeWidgetItem(fileItem);
        btRoot->setText(0, QString("Block Types (%1)").arg(nif.block_types.size()));
        for (size_t i = 0; i < nif.block_types.size(); i++) {
            auto* bt = new QTreeWidgetItem(btRoot);
            bt->setText(0, QString("[%1]").arg(i));
            bt->setText(1, QString::fromStdString(nif.block_types[i]));
        }
    }

    // Nodes (scene graph)
    if (!nif.nodes.empty()) {
        auto* nodesRoot = new QTreeWidgetItem(tree_);
        nodesRoot->setText(0, QString("Nodes (%1)").arg(nif.nodes.size()));
        nodesRoot->setExpanded(true);
        for (size_t i = 0; i < nif.nodes.size(); i++) {
            const auto& node = nif.nodes[i];
            auto* item = new QTreeWidgetItem(nodesRoot);
            item->setText(0, node.name.empty() ? QString("Node %1").arg(i)
                                               : QString::fromStdString(node.name));
            QStringList details;
            details << QString::fromStdString(node.type_name);
            if (!node.children.empty())
                details << QString("%1 children").arg(node.children.size());
            if (node.data_ref >= 0)
                details << QString("data=%1").arg(node.data_ref);
            item->setText(1, details.join(" | "));
        }
    }

    // Meshes
    if (!nif.meshes.empty()) {
        auto* meshRoot = new QTreeWidgetItem(tree_);
        meshRoot->setText(0, QString("Meshes (%1)").arg(nif.meshes.size()));
        meshRoot->setExpanded(true);
        for (size_t i = 0; i < nif.meshes.size(); i++) {
            const auto& mesh = nif.meshes[i];
            auto* item = new QTreeWidgetItem(meshRoot);
            item->setText(0, QString("Mesh %1").arg(i));
            // Link to render mesh for selection
            const auto* shown = gl_widget_->nifMesh(mesh.block_index);
            if (shown) item->setData(0, Qt::UserRole + 1, shown->index);

            QStringList details;
            details << QString::fromStdString(mesh.block_type);
            details << QString("%1 verts").arg(mesh.vertices.size());
            details << QString("%1 tris").arg(mesh.triangles.size());
            if (mesh.has_vertex_colors) details << "colors";
            if (mesh.has_tangents) details << "tangents";
            if (shown && shown->never_drawn) details << "LOD never drawn";
            else if (shown && shown->lod_level > 0) details << QString("LOD %1").arg(shown->lod_level);
            else if (!shown) details << "not in the scene";
            details << QString("bound r=%1").arg(static_cast<double>(mesh.bound_radius), 0, 'f', 1);
            item->setText(1, details.join(" | "));
        }
    }

    // Materials
    if (!nif.materials.empty()) {
        auto* matRoot = new QTreeWidgetItem(tree_);
        matRoot->setText(0, QString("Materials (%1)").arg(nif.materials.size()));
        for (size_t i = 0; i < nif.materials.size(); i++) {
            const auto& mat = nif.materials[i];
            auto* item = new QTreeWidgetItem(matRoot);
            item->setText(0, mat.name.empty() ? QString("Material %1").arg(i)
                                              : QString::fromStdString(mat.name));
            QStringList details;
            details << QString("alpha=%1").arg(static_cast<double>(mat.alpha), 0, 'f', 2);
            details << QString("gloss=%1").arg(static_cast<double>(mat.glossiness), 0, 'f', 1);
            item->setText(1, details.join(" | "));
        }
    }

    // Textures
    if (!nif.textures.empty()) {
        auto* texRoot = new QTreeWidgetItem(tree_);
        texRoot->setText(0, QString("Textures (%1)").arg(nif.textures.size()));
        for (size_t i = 0; i < nif.textures.size(); i++) {
            const auto& tex = nif.textures[i];
            auto* item = new QTreeWidgetItem(texRoot);
            item->setText(0, QString("Texture %1").arg(i));
            item->setText(1, tex.filename.empty()
                ? QString("(block %1)").arg(tex.block_index)
                : QString::fromStdString(tex.filename));
        }
    }

    // Animations
    if (!nif.sequences.empty()) {
        auto* animRoot = new QTreeWidgetItem(tree_);
        animRoot->setText(0, QString("Animations (%1)").arg(nif.sequences.size()));
        for (size_t i = 0; i < nif.sequences.size(); i++) {
            const auto& seq = nif.sequences[i];
            auto* item = new QTreeWidgetItem(animRoot);
            item->setText(0, QString::fromStdString(seq.name));
            item->setText(1, QString("%1 blocks, %2-%3s")
                .arg(seq.controlled_blocks.size())
                .arg(static_cast<double>(seq.start_time), 0, 'f', 2)
                .arg(static_cast<double>(seq.stop_time), 0, 'f', 2));
        }
    }

    tree_->expandToDepth(0);
    buildingTree_ = false;
}

void MainWindow::onTreeItemSelected() {
    auto* item = tree_->currentItem();
    if (!item) return;

    QVariant meshData = item->data(0, Qt::UserRole + 1);
    if (meshData.isValid()) {
        gl_widget_->setSelectedIndex(meshData.toInt());
        statusBar()->showMessage(item->text(0) + "  " + item->text(1), 5000);
    } else {
        gl_widget_->setSelectedIndex(-1);
        statusBar()->showMessage(item->text(0) + "  " + item->text(1), 5000);
    }
}
