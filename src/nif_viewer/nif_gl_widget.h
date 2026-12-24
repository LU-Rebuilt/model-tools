#pragma once
// nif_gl_widget.h — NIF viewer GL viewport subclass.
// Draws a NIF with its textures, colors, skins and animations, and an optional HKX collision overlay.
//
// Colors follow the client's default LEGO shader: vertex colors replace the material's color, and a texture
// lies over it by its alpha, or alone when there are no vertex colors. Parts tagged for another shader
// ("S30__name") get texture times color, or the maelstrom pattern. Light is one plain light, without reflections and highlights.

#include "gl_viewport_widget.h"
#include "gamebryo/nif/nif_reader.h"
#include "gamebryo/nif/nif_scene_anim.h"
#include "gamebryo/nif/nif_texture.h"
#include "havok/types/hkx_types.h"

#include <QColor>
#include <QElapsedTimer>
#include <QImage>
#include <QOpenGLShaderProgram>
#include <QOpenGLTexture>
#include <QTimer>

#include <map>
#include <memory>
#include <optional>
#include <vector>

namespace nif_viewer {

class NifGLWidget : public gl_viewport::BaseGLViewport {
    Q_OBJECT
public:
    explicit NifGLWidget(QWidget* parent = nullptr);
    ~NifGLWidget() override;

    // path: where the file is, to find its textures
    bool loadNif(const std::vector<uint8_t>& data, const QString& path = {});

    // For loadNif: the object's shader in the database (mapShaders.id), for parts that do not name
    // their own. 0: not known. color: of an item, shown by the shaders that do so in the game.
    void setShader(int id, std::optional<QColor> color = {}) {
        shader_id_ = id;
        own_color_ = color;
    }

    // Another model on one of this model's nodes, which it then follows: a hat, a sword.
    // offset: from its own space to the node's, column by column. shader: as for setShader.
    // color: of the item. As in the game, only the LEGO and the item shaders show it; so does 0.
    // False if there is no such node, or it cannot be read.
    bool attach(const std::vector<uint8_t>& data, const QString& path, const std::string& node, const std::array<float, 16>& offset,
                std::optional<QColor> color = {}, int shader = 0);
    // This picture as the base texture of the model itself, not of what is attached.
    void paint(const QImage& picture);

    // Load HKX collision data as overlay meshes
    void loadHkxOverlay(const Hkx::ParseResult& hkxResult);
    void clearHkxOverlay();

    uint32_t totalVertices() const { return total_vertices_; }
    uint32_t totalTriangles() const { return total_triangles_; }
    uint32_t blockCount() const { return block_count_; }

    // Where a NIF geometry block ended up: its index for setSelectedIndex, and its LOD level.
    struct NifMeshInfo {
        int index = -1;
        int lod_level = 0;
        bool never_drawn = false;
    };
    // nullptr if no node of the file draws the block.
    const NifMeshInfo* nifMesh(uint32_t block_index) const {
        auto it = nifMeshes_.find(block_index);
        return it == nifMeshes_.end() ? nullptr : &it->second;
    }

    // The model's animations; nullptr without a model. After play() or stop() on it, call setTime.
    lu::assets::NifScenePlayer* animation() { return player_ ? &*player_ : nullptr; }
    void setPlaying(bool on);
    float time() const { return time_; }
    void setTime(float seconds);
    // After setTime for another animation: move the camera along if that has the model somewhere
    // else. Minifigs rest above the ground, and their animations have them on it.
    void follow();

    QStringList missingTextures() const { return missing_; }

    bool showNif = true;
    bool showHkx = true;
    bool showColors = true;   // textures and colors; off: every part plain gray

signals:
    void fileLoaded(uint32_t blocks, uint32_t vertices, uint32_t triangles);
    void timeChanged(float seconds);

protected:
    void onInitGL() override;
    void paintGL() override;
    void drawBackground() override;

private:
    struct Layer {                         // a texture on a part
        int picture = -1;                  // in pictures_
        bool wrap_u = true, wrap_v = true;
        bool second_uv = false;
        uint32_t slot = 0;
        lu::assets::NifTextureTransform transform;
        std::array<float, 6> matrix{1, 0, 0, 0, 1, 0};
    };
    struct Part {
        lu::assets::NifRenderMesh local;   // in its own space; its vertices are not needed for drawing
        std::vector<float> uv, uv2, colors;
        bool lego = true;                  // see the top of this file
        float glowing = 0;                 // likewise: the emissive shaders
        bool solid = false;
        int darkling = 0;                  // the maelstrom pattern: see the pixel shader
        Layer base, dark;
        std::array<float, 4> diffuse{};    // and alpha
        std::array<float, 3> emissive{};
        int attached = -1;                 // in attached_; -1: of the model itself
        bool shown = true;                 // the level of detail and the part's own flags allow it
    };
    struct Attached {
        lu::assets::NifFile nif;
        lu::assets::NifScenePlayer player;
        uint32_t node;                     // of the model itself
        std::array<float, 16> offset;
        std::optional<QColor> color;
        int shader = 0;
    };
    void releaseGL();
    std::array<float, 3> middle(float* size = nullptr) const;  // of what is shown
    void buildMeshData(const lu::assets::NifFile& nif);
    void addParts(const lu::assets::NifFile& nif, int attached);
    Layer layer(const lu::assets::NifFile& nif, int32_t source, uint8_t clamp, const lu::assets::NifTextureTransform& transform, uint32_t slot,
                const lu::assets::NifValue* description);
    void drawPart(int mesh);
    QOpenGLTexture* texture(int picture);

    lu::assets::NifFile nif_;
    std::vector<Attached> attached_;
    std::vector<Part> parts_;              // as meshes_[0..nifMeshCount_)
    std::optional<lu::assets::NifScenePlayer> player_;
    std::vector<QImage> pictures_;
    std::map<int32_t, int> picture_of_;    // by the source texture's block
    std::vector<std::unique_ptr<QOpenGLTexture>> textures_;
    std::unique_ptr<QOpenGLShaderProgram> shader_;
    lu::assets::NifTextureFinder finder_;
    QString path_;
    int shader_id_ = 0;
    std::optional<QColor> own_color_;
    QStringList missing_;
    QTimer clock_;
    QElapsedTimer since_;
    float time_ = 0;
    std::array<float, 3> seen_{};          // the middle of the model when the camera was put on it

    int nifMeshCount_ = 0;   // meshes_[0..nifMeshCount_) are NIF
    // meshes_[nifMeshCount_..end) are HKX overlay
    std::map<uint32_t, NifMeshInfo> nifMeshes_;   // by NifMesh::block_index

    uint32_t total_vertices_ = 0;
    uint32_t total_triangles_ = 0;
    uint32_t block_count_ = 0;
};

} // namespace nif_viewer
