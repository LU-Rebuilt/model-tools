#pragma once

#include "nif_gl_widget.h"

#include <QMainWindow>
#include <QComboBox>
#include <QLabel>
#include <QPushButton>
#include <QSlider>
#include <QToolBar>
#include <QTreeWidget>
#include <QString>

#include "gamebryo/nif/nif_reader.h"

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);
    // A .nif, or a .kfm with its model and all its animations
    bool openFile(const QString& path);
    // A .kf for the model that is open
    bool openAnimation(const QString& path);
    nif_viewer::NifGLWidget* view() { return gl_widget_; }

private slots:
    void onFileOpen();
    void onFileLoaded(uint32_t blocks, uint32_t vertices, uint32_t triangles);
    void onGenerateHkx();
    void onSaveHkx();
    void onTreeItemSelected();

private:
    void buildTree();
    struct Animation { QString name, file; size_t sequence = 0; };
    void fillAnimations(std::vector<Animation> list, const QString& chosen = {});
    void playAnimation(int row);
    // The animations of the .kfm files in the client that are for this model
    std::vector<Animation> animationsFor(const QString& model);
    static std::vector<Animation> animationsIn(const QString& kfm, QString* model = nullptr);

    nif_viewer::NifGLWidget* gl_widget_ = nullptr;
    QLabel* status_label_ = nullptr;
    QTreeWidget* tree_ = nullptr;
    QToolBar* anim_bar_ = nullptr;
    QComboBox* sequences_ = nullptr;    // row 0: only what the model does by itself
    QPushButton* play_ = nullptr;
    QSlider* time_ = nullptr;           // milliseconds of one round
    QLabel* anim_label_ = nullptr;
    std::vector<Animation> animations_;
    std::map<QString, QStringList> kfms_;  // of each res folder: its .kfm files
    lu::assets::NifFile currentNif_;
    QString currentFilePath_;
    bool hasNif_ = false;
    bool buildingTree_ = false;
};
