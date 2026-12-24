#include "nif_gl_widget.h"
#include "gl_helpers.h"
#include "gamebryo/nif/nif_geometry.h"
#include "havok/converters/hkx_geometry.h"

#include <QDir>
#include <QFile>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <algorithm>
#include <cmath>
#include <utility>

namespace nif_viewer {

using namespace lu::assets;
using gl_viewport::RenderMesh;

namespace {

const char* kVertexShader = R"(#version 120
attribute vec3 normal;
attribute vec2 uv, uv2;
uniform bool baseSecond;
attribute vec4 color;
varying vec3 n;
varying vec2 baseUv, darkUv;
varying vec4 vertexColor;
uniform vec3 baseU, baseV, darkU, darkV;
uniform bool darkSecond;
void main() {
    n = normal;
    vec3 first = vec3(baseSecond ? uv2 : uv, 1.0), second = vec3(darkSecond ? uv2 : uv, 1.0);
    baseUv = vec2(dot(first, baseU), dot(first, baseV));
    darkUv = vec2(dot(second, darkU), dot(second, darkV));
    vertexColor = color;
    gl_Position = ftransform();
}
)";
const char* kPixelShader = R"(#version 120
varying vec3 n;
varying vec2 baseUv, darkUv;
varying vec4 vertexColor;
uniform sampler2D base, dark;
uniform bool hasBase, hasDark, hasColors, lego;
uniform int darkling;      // the maelstrom pattern: 0 none, 1 where the vertex alpha is near emissive.r, 2 by the vertex alpha
uniform vec4 diffuse;      // and alpha
uniform vec3 emissive;
uniform int test;          // the alpha test: 0 always, 1 <, 2 =, 3 <=, 4 >, 5 !=, 6 >=, 7 never
uniform float threshold;
uniform float glowing;     // the emissive shaders: how bright the glow is, 0 for other shaders. The vertex alpha says where
uniform bool solid;        // the vertex alpha does not make it see-through
bool passes(float a) {
    if (test == 1) return a < threshold;
    if (test == 2) return abs(a - threshold) < 0.002;
    if (test == 3) return a <= threshold;
    if (test == 4) return a > threshold;
    if (test == 5) return abs(a - threshold) >= 0.002;
    if (test == 6) return a >= threshold;
    return test != 7;
}
void main() {
    vec4 color = hasColors ? vec4(vertexColor.rgb, vertexColor.a * diffuse.a) : diffuse;
    if (hasBase) {
        vec4 t = texture2D(base, baseUv);
        if (!lego) color *= t;
        else if (hasColors) color.rgb = mix(color.rgb, t.rgb, t.a);
        else color = vec4(t.rgb, diffuse.a);
    }
    vec3 glow = emissive;
    float glows = 0.0;
    if (solid && hasColors) color.a = diffuse.a;
    if (glowing > 0.0) {
        glows = clamp((hasColors ? vertexColor.a : 1.0) * emissive.r, 0.0, 1.0);
        glow = vec3(0.0);
        color.a = 1.0;
        if (hasBase) {
            vec4 t = texture2D(base, baseUv);
            color = vec4(t.rgb * (hasColors ? vertexColor.rgb : vec3(1.0)), t.a);
        }
    }
    if (hasDark && darkling != 0) {
        float a = hasColors ? vertexColor.a : 1.0, much = a;
        if (darkling == 1) {
            float d = abs(emissive.r - a);
            much = 1.0 - clamp((min(d, 1.0 - d) - emissive.g * 0.5) * emissive.b * 100.0, 0.0, 1.0);
            glow = vec3(0.0);  // here it only holds those numbers
        }
        vec4 over = texture2D(dark, darkUv);
        color = vec4(mix(color.rgb, over.rgb, over.a * much), 1.0);
    }
    if (!passes(color.a)) discard;
    float l = length(n) > 0.0 ? abs(dot(normalize(n), normalize(vec3(0.4, 1.0, 0.6)))) : 1.0;
    vec3 lit = color.rgb * (0.5 + 0.55 * l) + glow * color.rgb;
    gl_FragColor = vec4(min(mix(lit, color.rgb * glowing, glows), 1.0), color.a);
}
)";

// "S30__name": the multishader's tag, or 0 without one
int shader_tag(const NifRenderMesh& m) {
    for (const auto& n : m.source_node_chain) {
        size_t i = 1;
        if (n.name.size() < 4 || (n.name[0] != 'S' && n.name[0] != 's')) continue;
        while (i < n.name.size() && std::isdigit(static_cast<unsigned char>(n.name[i]))) ++i;
        if (i > 1 && i < 5 && n.name.compare(i, 2, "__") == 0) return std::atoi(n.name.c_str() + 1);
    }
    return 0;
}

// mapShaders.id of those that lay the texture over the vertex color by its alpha, as the LEGO one
bool lays_over(int shader) {
    for (int s : {1, 6, 9, 11, 19, 21, 38, 39, 40, 43, 45, 46, 63, 65, 66, 78, 82, 92, 93, 101}) if (s == shader) return true;
    return false;
}

} // namespace

NifGLWidget::NifGLWidget(QWidget* parent) : BaseGLViewport(parent) {
    showWireframe = false;
    clock_.setInterval(16);
    connect(&clock_, &QTimer::timeout, this, [this] { setTime(time_ + static_cast<float>(since_.restart()) / 1000.0f); });
}

NifGLWidget::~NifGLWidget() {
    if (context()) disconnect(context(), nullptr, this, nullptr);  // the base class ends it, when this is gone
    releaseGL();
}

void NifGLWidget::releaseGL() {
    if (!isValid()) return;
    makeCurrent();
    for (auto& t : textures_) t.reset();
    shader_.reset();
    doneCurrent();
}

void NifGLWidget::onInitGL() {
    glEnable(GL_LIGHTING);
    glEnable(GL_LIGHT0);
    glEnable(GL_COLOR_MATERIAL);
    glEnable(GL_NORMALIZE);

    GLfloat light_pos[] = {1.0f, 1.0f, 1.0f, 0.0f};
    GLfloat light_amb[] = {0.25f, 0.25f, 0.25f, 1.0f};
    GLfloat light_dif[] = {0.8f, 0.8f, 0.8f, 1.0f};
    glLightfv(GL_LIGHT0, GL_POSITION, light_pos);
    glLightfv(GL_LIGHT0, GL_AMBIENT, light_amb);
    glLightfv(GL_LIGHT0, GL_DIFFUSE, light_dif);

    // Textures must go before their context does. A widget that comes into another window gets a new
    // one, and makes them again when it draws.
    connect(context(), &QOpenGLContext::aboutToBeDestroyed, this, &NifGLWidget::releaseGL, Qt::DirectConnection);
    shader_ = std::make_unique<QOpenGLShaderProgram>();
    if (!shader_->addShaderFromSourceCode(QOpenGLShader::Vertex, kVertexShader) ||
        !shader_->addShaderFromSourceCode(QOpenGLShader::Fragment, kPixelShader) || !shader_->link())
        shader_.reset();  // plain gray instead
}

bool NifGLWidget::loadNif(const std::vector<uint8_t>& data, const QString& path) {
    try {
        nif_ = nif_parse(std::span<const uint8_t>(data.data(), data.size()));
        path_ = path;
        buildMeshData(nif_);
        block_count_ = nif_.num_blocks;
        setTime(0);
        fitToVisible();
        seen_ = middle();
        emit fileLoaded(block_count_, total_vertices_, total_triangles_);
        return true;
    } catch (...) {
        clearMeshes();
        parts_.clear();
        player_.reset();
        nifMeshCount_ = 0;
        total_vertices_ = total_triangles_ = block_count_ = 0;
        update();
        return false;
    }
}

NifGLWidget::Layer NifGLWidget::layer(const NifFile& nif, int32_t source, uint8_t clamp, const NifTextureTransform& transform, uint32_t slot,
                                      const NifValue* description) {
    Layer l;
    l.slot = slot;
    l.transform = transform;
    l.wrap_u = clamp & 2;
    l.wrap_v = clamp & 1;
    if (description)
        for (const auto& f : description->fields()) if (f.name == "Flags") l.second_uv = (f.value.as_int() & 0xff) != 0;
    if (source < 0) return l;
    if (const auto known = picture_of_.find(source); known != picture_of_.end()) {
        l.picture = known->second;
        return l;
    }
    QImage image;
    for (const auto& t : nif.textures) {
        if (static_cast<int32_t>(t.block_index) != source) continue;
        const QString name = QString::fromStdString(t.filename);
        try {
            DdsImage d;
            if (t.pixel_data_ref >= 0) {
                d = nif_embedded_texture(nif, t.pixel_data_ref);
            } else if (const auto file = finder_.find(QFile::encodeName(path_).toStdString(), t.filename)) {
                const auto u = file->u8string();
                QFile f(QString::fromUtf8(reinterpret_cast<const char*>(u.data()), static_cast<qsizetype>(u.size())));
                if (f.open(QIODevice::ReadOnly)) {
                    const QByteArray bytes = f.readAll();
                    if (bytes.startsWith("DDS ")) d = dds_decode({reinterpret_cast<const uint8_t*>(bytes.constData()), static_cast<size_t>(bytes.size())});
                    else image = QImage::fromData(bytes).convertToFormat(QImage::Format_RGBA8888);
                }
            }
            if (d.width) image = QImage(d.rgba.data(), static_cast<int>(d.width), static_cast<int>(d.height), static_cast<int>(d.width) * 4, QImage::Format_RGBA8888).copy();
        } catch (const std::exception&) {}
        if (image.isNull()) missing_ << (name.isEmpty() ? QString("the picture in block %1").arg(t.pixel_data_ref) : name);
    }
    if (!image.isNull()) {
        l.picture = static_cast<int>(pictures_.size());
        pictures_.push_back(image);
    }
    picture_of_[source] = l.picture;
    return l;
}

void NifGLWidget::buildMeshData(const NifFile& nif) {
    clearMeshes();
    nifMeshCount_ = 0;
    nifMeshes_.clear();
    parts_.clear();
    attached_.clear();
    pictures_.clear();
    missing_.clear();
    if (isValid()) makeCurrent();
    textures_.clear();
    if (isValid()) doneCurrent();
    time_ = 0;
    setPlaying(false);
    player_.emplace(nif);

    total_vertices_ = total_triangles_ = 0;
    addParts(nif, -1);
}

void NifGLWidget::addParts(const NifFile& nif, int attached) {
    picture_of_.clear();  // by the blocks of one file
    auto extraction = extractNifRenderGeometry(nif_without_transforms(nif));
    total_vertices_ += extraction.total_vertices;
    total_triangles_ += extraction.total_triangles;

    for (auto& em : extraction.meshes) {
        RenderMesh rm;
        rm.color[0] = 0.6f; rm.color[1] = 0.65f; rm.color[2] = 0.7f; rm.color[3] = 1.0f;
        rm.wireColor[0] = 0.1f; rm.wireColor[1] = 0.1f; rm.wireColor[2] = 0.1f;
        rm.label = "NIF: " + em.name;
        rm.vertices.resize(em.vertices.size() * 3);
        rm.normals.resize(em.vertices.size() * 3);
        rm.indices = em.indices;
        if (attached < 0) nifMeshes_[em.source_mesh_block] = {meshCount(), static_cast<int>(em.lod_level), em.lod_never_drawn};

        Part part;
        part.attached = attached;
        // The game shows one LOD level at a time: show the most detailed one. The others
        // appear when selected in the tree.
        part.shown = em.lod_level == 0 && !em.lod_never_drawn;
        rm.visible = part.shown;
        // Without a tag the object's row in the database names the shader; nearly always the LEGO one. That one takes no alpha
        // from the texture, so a part that blends and has no vertex colors is made for a shader that does (the overhead icons).
        const auto& state = em.material.resolved_state;
        int tag = shader_tag(em);
        if (tag == 0) tag = attached < 0 ? shader_id_ : attached_[static_cast<size_t>(attached)].shader;
        part.lego = tag ? lays_over(tag) : em.has_vertex_colors || !state.has_alpha || !(state.alpha_flags & 1);
        part.glowing = tag == 46 ? 1.0f : tag == 19 ? 10.0f : 0.0f;
        part.solid = tag == 40;
        part.darkling = tag == 65 || tag == 66 || tag == 92 || tag == 93 ? 1 : tag == 67 || tag == 94 ? 2 : 0;
        for (const auto& v : em.vertices) {
            part.uv.insert(part.uv.end(), v.uv, v.uv + 2);
            part.uv2.insert(part.uv2.end(), v.uv2, v.uv2 + 2);
            if (em.has_vertex_colors) part.colors.insert(part.colors.end(), v.color, v.color + 4);
        }
        const int shader = attached < 0 ? shader_id_ : attached_[static_cast<size_t>(attached)].shader;
        const auto& color = attached < 0 ? own_color_ : attached_[static_cast<size_t>(attached)].color;
        if (color && ((shader == 0 && attached >= 0) || shader == 1 || shader == 23 || shader == 90)) {
            // The item shaders multiply the vertex colors with it, the LEGO one takes it instead of them.
            const bool times = shader == 23 || shader == 90;
            const float with[4] = {color->redF(), color->greenF(), color->blueF(), 1.0f};
            if (part.colors.empty()) part.colors.assign(em.vertices.size() * 4, 1.0f);
            for (size_t k = 0; k < part.colors.size(); ++k)
                if (times || k % 4 != 3) part.colors[k] = (times ? part.colors[k] : 1.0f) * with[k % 4];
        }
        const auto& source = em.material.resolved_state.sources.texturing;
        if (source.present)
            for (const auto& t : nif.texturing_properties) {
                if (t.block_index != source.property_block) continue;
                const NifObject* o = t.block_index < nif.objects.size() ? &nif.objects[t.block_index] : nullptr;
                part.base = layer(nif, t.base_texture_source_ref, t.base_texture_clamp_mode, t.base_texture_transform, 0, o ? o->find("Base Texture") : nullptr);
                // The maelstrom pattern, or for other shaders where the part shines, which is not drawn here
                part.dark = layer(nif, t.dark_texture_source_ref, t.dark_texture_clamp_mode, t.dark_texture_transform, 1, o ? o->find("Dark Texture") : nullptr);
                if (tag == 0 && part.dark.picture >= 0) {  // not known which: by the picture's name
                    QString name;
                    for (const auto& x : nif.textures) if (static_cast<int32_t>(x.block_index) == t.dark_texture_source_ref) name = QString::fromStdString(x.filename).toLower();
                    if (!name.contains("spec") && !name.contains("_ks") && !name.contains("gloss") && !name.contains("reveal")) part.darkling = 1;
                }
            }
        part.local = std::move(em);
        parts_.push_back(std::move(part));
        addMesh(std::move(rm));
    }
    nifMeshCount_ = meshCount();
    textures_.resize(pictures_.size());
}

bool NifGLWidget::attach(const std::vector<uint8_t>& data, const QString& path, const std::string& node, const std::array<float, 16>& offset,
                         std::optional<QColor> color, int shader) {
    if (!player_ || meshCount() != nifMeshCount_) return false;  // before any collision overlay
    const auto at = std::find_if(nif_.nodes.begin(), nif_.nodes.end(), [&](const NifNode& n) { return n.name == node; });
    if (at == nif_.nodes.end()) return false;
    try {
        NifFile nif = nif_parse(std::span<const uint8_t>(data.data(), data.size()));
        NifScenePlayer player(nif);
        attached_.push_back({std::move(nif), std::move(player), at->block_index, offset, color, shader});
    } catch (const std::exception&) {
        return false;
    }
    const QString own = std::exchange(path_, path);  // its textures are found from there
    addParts(attached_.back().nif, static_cast<int>(attached_.size()) - 1);
    path_ = own;
    setTime(time_);
    return true;
}

void NifGLWidget::paint(const QImage& picture) {
    const int at = static_cast<int>(pictures_.size());
    pictures_.push_back(picture.convertToFormat(QImage::Format_RGBA8888));
    textures_.resize(pictures_.size());
    for (Part& p : parts_)
        if (p.attached < 0) {
            p.base.picture = at;
            p.darkling = 0;
            p.glowing = 0;
            p.lego = false;  // texture times color: the shades are in the vertex colors
        }
    update();
}

void NifGLWidget::setPlaying(bool on) {
    if (on && player_) {
        since_.start();
        clock_.start();
    } else {
        clock_.stop();
    }
}

void NifGLWidget::setTime(float seconds) {
    time_ = seconds;
    if (!player_) return;
    const NifPose own = player_->at(seconds);
    // What is attached: its own pose, then the place of the node it is on
    auto times = [](const std::array<float, 16>& a, const std::array<float, 16>& b) {
        std::array<float, 16> out{};
        for (size_t c = 0; c < 4; ++c)
            for (size_t r = 0; r < 4; ++r)
                for (size_t k = 0; k < 4; ++k) out[c * 4 + r] += a[k * 4 + r] * b[c * 4 + k];
        return out;
    };
    std::vector<NifPose> poses;
    for (const Attached& a : attached_) {
        NifPose p = a.player.at(seconds);
        const auto node = own.nodes.find(a.node);
        const auto place = node == own.nodes.end() ? a.offset : times(node->second, a.offset);
        for (auto& [block, m] : p.nodes) m = times(place, m);
        for (auto& [block, g] : p.geometry) g.world = times(place, g.world);
        poses.push_back(std::move(p));
    }
    for (size_t i = 0; i < parts_.size() && i < meshes_.size(); ++i) {
        Part& part = parts_[i];
        const Attached* attached = part.attached < 0 ? nullptr : &attached_[static_cast<size_t>(part.attached)];
        const NifPose& pose = attached ? poses[static_cast<size_t>(part.attached)] : own;
        const NifRenderMesh& local = part.local;
        RenderMesh& mesh = meshes_[i];
        const auto found = pose.geometry.find(local.source_node_block);
        if (found == pose.geometry.end()) continue;
        const NifGeometryState& s = found->second;
        mesh.visible = part.shown && s.visible;
        if (!nif_skin(attached ? attached->nif : nif_, local, pose, mesh.vertices, mesh.normals)) {
            const auto& w = s.world;
            for (size_t v = 0; v < local.vertices.size(); ++v) {
                const auto& from = local.vertices[v];
                for (size_t k = 0; k < 3; ++k) {
                    mesh.vertices[v * 3 + k] = w[k] * from.position[0] + w[4 + k] * from.position[1] + w[8 + k] * from.position[2] + w[12 + k];
                    mesh.normals[v * 3 + k] = w[k] * from.normal[0] + w[4 + k] * from.normal[1] + w[8 + k] * from.normal[2];
                }
            }
        }
        if (s.has_material) {
            part.diffuse = {s.diffuse[0], s.diffuse[1], s.diffuse[2], std::clamp(s.alpha, 0.0f, 1.0f)};
            part.emissive = s.emissive;
        } else {
            part.diffuse = {1, 1, 1, 1};
            part.emissive = {};
        }
        for (Layer* l : {&part.base, &part.dark}) {
            const NifGeometryState::Texture* moved = nullptr;
            for (const auto& t : s.textures) if (!t.shader_map && t.slot == l->slot) moved = &t;
            l->matrix = nif_texture_matrix(l->transform, moved);
        }
    }
    emit timeChanged(time_);
    update();
}

std::array<float, 3> NifGLWidget::middle(float* size) const {
    std::array<float, 3> low{}, high{}, out{};
    computeVisibleBounds(low.data(), high.data());
    for (size_t k = 0; k < 3; ++k) {
        out[k] = (low[k] + high[k]) / 2;
        if (size) *size = std::max(*size, high[k] - low[k]);
    }
    return out;
}

void NifGLWidget::follow() {
    float size = 0, moved = 0;
    const auto now = middle(&size);
    for (size_t k = 0; k < 3; ++k) moved = std::max(moved, std::abs(now[k] - seen_[k]));
    if (moved <= size / 4) return;  // a step or a jump is no reason to move the view
    camera().centerX += now[0] - seen_[0];
    camera().centerY += now[1] - seen_[1];
    camera().centerZ += now[2] - seen_[2];
    seen_ = now;
    update();
}

void NifGLWidget::loadHkxOverlay(const Hkx::ParseResult& hkxResult) {
    // Remove any previous HKX overlay meshes
    clearHkxOverlay();

    // Extract geometry from the HKX result
    auto geo = Hkx::extractGeometry(hkxResult);

    for (auto& em : geo.meshes) {
        if (em.vertices.empty() || em.indices.empty()) continue;
        RenderMesh rm;
        // Collision meshes: semi-transparent red/orange
        rm.color[0] = 1.0f; rm.color[1] = 0.4f; rm.color[2] = 0.2f; rm.color[3] = 0.4f;
        rm.wireColor[0] = 1.0f; rm.wireColor[1] = 0.5f; rm.wireColor[2] = 0.2f;
        rm.label = "HKX: " + em.label;
        rm.vertices = std::move(em.vertices);
        rm.indices = std::move(em.indices);
        addMesh(std::move(rm));
    }

    update();
}

void NifGLWidget::clearHkxOverlay() {
    // Remove meshes from nifMeshCount_ to end
    while (meshCount() > nifMeshCount_)
        removeMesh(meshCount() - 1);
    update();
}

QOpenGLTexture* NifGLWidget::texture(int picture) {
    if (picture < 0 || picture >= static_cast<int>(textures_.size())) return nullptr;
    auto& t = textures_[static_cast<size_t>(picture)];
    if (!t) {
        t = std::make_unique<QOpenGLTexture>(pictures_[static_cast<size_t>(picture)]);  // its first row is v = 0, as in Direct3D
        t->setMinMagFilters(QOpenGLTexture::LinearMipMapLinear, QOpenGLTexture::Linear);
    }
    return t.get();
}

void NifGLWidget::drawPart(int index) {
    const RenderMesh& mesh = meshes_[static_cast<size_t>(index)];
    const Part& part = parts_[static_cast<size_t>(index)];
    const auto& state = part.local.material.resolved_state;
    auto* gl = QOpenGLContext::currentContext()->functions();
    auto& s = *shader_;
    s.bind();

    auto bind = [&](const Layer& l, int unit, const char* name, const char* has, const char* u, const char* v) {
        QOpenGLTexture* t = texture(l.picture);
        s.setUniformValue(has, t != nullptr);
        s.setUniformValue(name, unit);
        s.setUniformValue(u, l.matrix[0], l.matrix[1], l.matrix[2]);
        s.setUniformValue(v, l.matrix[3], l.matrix[4], l.matrix[5]);
        if (!t) return;
        t->setWrapMode(QOpenGLTexture::DirectionS, l.wrap_u ? QOpenGLTexture::Repeat : QOpenGLTexture::ClampToEdge);
        t->setWrapMode(QOpenGLTexture::DirectionT, l.wrap_v ? QOpenGLTexture::Repeat : QOpenGLTexture::ClampToEdge);
        t->bind(static_cast<uint>(unit));
    };
    bind(part.base, 0, "base", "hasBase", "baseU", "baseV");
    bind(part.dark, 1, "dark", "hasDark", "darkU", "darkV");
    s.setUniformValue("baseSecond", part.base.second_uv);
    s.setUniformValue("darkSecond", part.dark.second_uv);
    s.setUniformValue("lego", part.lego);
    s.setUniformValue("darkling", part.darkling);
    s.setUniformValue("glowing", part.glowing);
    s.setUniformValue("solid", part.solid);
    s.setUniformValue("hasColors", !part.colors.empty());
    s.setUniformValue("diffuse", part.diffuse[0], part.diffuse[1], part.diffuse[2], part.diffuse[3]);
    s.setUniformValue("emissive", part.emissive[0], part.emissive[1], part.emissive[2]);

    // NiAlphaProperty: 1 blend, 2-5 source, 6-9 destination, 10 test, 11-13 its function (counted from bit 0 as 1)
    const bool blends = state.has_alpha && (state.alpha_flags & 1), tests = state.has_alpha && (state.alpha_flags & 0x200);
    s.setUniformValue("test", tests ? state.alpha_flags >> 10 & 7 : 0);
    s.setUniformValue("threshold", state.alpha_threshold / 255.0f);
    if (blends) {
        static const GLenum factors[] = {GL_ONE, GL_ZERO, GL_SRC_COLOR, GL_ONE_MINUS_SRC_COLOR, GL_DST_COLOR, GL_ONE_MINUS_DST_COLOR, GL_SRC_ALPHA,
                                         GL_ONE_MINUS_SRC_ALPHA, GL_DST_ALPHA, GL_ONE_MINUS_DST_ALPHA, GL_SRC_ALPHA_SATURATE};
        glEnable(GL_BLEND);
        glBlendFunc(factors[std::min(state.alpha_flags >> 1 & 15, 10)], factors[std::min(state.alpha_flags >> 5 & 15, 10)]);
    }
    if (state.has_z_buffer && !(state.z_buffer_flags & 2)) glDepthMask(GL_FALSE);

    auto attribute = [&](const char* name, const std::vector<float>& values, int width, std::initializer_list<float> none) {
        const int at = s.attributeLocation(name);
        if (at < 0) return;
        if (values.size() == mesh.vertices.size() / 3 * static_cast<size_t>(width)) {
            s.enableAttributeArray(at);
            s.setAttributeArray(at, values.data(), width);
        } else {
            s.disableAttributeArray(at);
            std::vector<float> v(none);
            s.setAttributeValue(at, v.data(), width, 1);
        }
    };
    glEnableClientState(GL_VERTEX_ARRAY);
    glVertexPointer(3, GL_FLOAT, 0, mesh.vertices.data());
    attribute("normal", mesh.normals, 3, {0, 0, 0});
    attribute("uv", part.uv, 2, {0, 0});
    attribute("uv2", part.uv2, 2, {0, 0});
    attribute("color", part.colors, 4, {1, 1, 1, 1});
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(mesh.indices.size()), GL_UNSIGNED_INT, mesh.indices.data());
    for (const char* name : {"normal", "uv", "uv2", "color"}) s.disableAttributeArray(name);
    glDisableClientState(GL_VERTEX_ARRAY);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    for (uint unit : {1u, 0u}) {
        gl->glActiveTexture(GL_TEXTURE0 + unit);
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    s.release();
}

void NifGLWidget::paintGL() {
    // Opaque for the window behind it, whatever is blended on top
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    camera().applyGLTransform();

    glDisable(GL_LIGHTING);
    drawBackground();
    glEnable(GL_LIGHTING);

    GLfloat light_pos[] = {1.0f, 1.0f, 1.0f, 0.0f};
    glLightfv(GL_LIGHT0, GL_POSITION, light_pos);

    if (meshes_.empty()) return;
    const bool colors = showColors && shader_;

    // Pass 1: Solid fill
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(1.0f, 1.0f);

    std::vector<std::pair<float, int>> see_through;  // drawn last, the farthest first
    float eye[3];
    camera().getPosition(eye);
    for (int mi = 0; mi < static_cast<int>(meshes_.size()); ++mi) {
        const auto& mesh = meshes_[mi];
        if (mesh.vertices.empty() || mesh.indices.empty() || (!mesh.visible && mi != selectedIdx_)) continue;

        bool isNif = (mi < nifMeshCount_);
        if (isNif && !showNif) continue;
        if (!isNif && !showHkx) continue;

        bool selected = (mi == selectedIdx_);

        if (isNif && colors && !selected) {
            const auto& state = parts_[static_cast<size_t>(mi)].local.material.resolved_state;
            if (state.has_alpha && (state.alpha_flags & 1)) {
                float low[3], high[3], d = 0;
                meshBounds(mesh, low, high);
                for (int k = 0; k < 3; ++k) d += std::pow((low[k] + high[k]) / 2 - eye[k], 2.0f);
                see_through.emplace_back(d, mi);
            } else {
                drawPart(mi);
            }
            continue;
        }

        glEnableClientState(GL_VERTEX_ARRAY);
        glVertexPointer(3, GL_FLOAT, 0, mesh.vertices.data());

        if (isNif) {
            // NIF: lit rendering with normals
            glEnable(GL_LIGHTING);
            if (!mesh.normals.empty()) {
                glEnableClientState(GL_NORMAL_ARRAY);
                glNormalPointer(GL_FLOAT, 0, mesh.normals.data());
            }
            if (selected) glColor3f(1.0f, 0.5f, 0.2f);
            else glColor3f(mesh.color[0], mesh.color[1], mesh.color[2]);
        } else {
            // HKX: unlit, semi-transparent
            glDisable(GL_LIGHTING);
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            if (selected) glColor4f(1.0f, 0.8f, 0.1f, 0.6f);
            else glColor4f(mesh.color[0], mesh.color[1], mesh.color[2], mesh.color[3]);
        }

        glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
        glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(mesh.indices.size()),
                       GL_UNSIGNED_INT, mesh.indices.data());

        if (!isNif) glDisable(GL_BLEND);
        glDisableClientState(GL_NORMAL_ARRAY);
        glDisableClientState(GL_VERTEX_ARRAY);
    }
    std::stable_sort(see_through.begin(), see_through.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    for (const auto& [distance, mi] : see_through) drawPart(mi);

    glDisable(GL_POLYGON_OFFSET_FILL);

    // Pass 2: Wireframe overlay (always unlit)
    if (showWireframe) {
        glDisable(GL_LIGHTING);
        glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);

        for (int mi = 0; mi < static_cast<int>(meshes_.size()); ++mi) {
            const auto& mesh = meshes_[mi];
            if (mesh.vertices.empty() || mesh.indices.empty() || (!mesh.visible && mi != selectedIdx_)) continue;

            bool isNif = (mi < nifMeshCount_);
            if (isNif && !showNif) continue;
            if (!isNif && !showHkx) continue;

            bool selected = (mi == selectedIdx_);
            glEnableClientState(GL_VERTEX_ARRAY);
            glVertexPointer(3, GL_FLOAT, 0, mesh.vertices.data());
            if (selected) glColor3f(1.0f, 1.0f, 0.0f);
            else glColor3f(mesh.wireColor[0], mesh.wireColor[1], mesh.wireColor[2]);
            glLineWidth(selected ? 2.0f : 1.0f);
            glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(mesh.indices.size()),
                           GL_UNSIGNED_INT, mesh.indices.data());
            glLineWidth(1.0f);
            glDisableClientState(GL_VERTEX_ARRAY);
        }

        glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    }

    glEnable(GL_LIGHTING);
}

void NifGLWidget::drawBackground() {
    gl_viewport::drawGrid(50.0f, 5.0f);
    gl_viewport::drawAxes(3.0f);
}

} // namespace nif_viewer
