#pragma once
// hkx_overlay.h — The meshes that show an HKX file over a model.
//
// What the client collides with is orange, in the size it collides with. Scene meshes of the
// file never collide: they are grey, and their label says so.

#include "havok/converters/hkx_geometry.h"
#include "render_mesh.h"

#include <utility>
#include <vector>

namespace model_tools {

inline std::vector<gl_viewport::RenderMesh> hkxOverlay(const Hkx::ParseResult& file) {
    std::vector<gl_viewport::RenderMesh> out;
    auto add = [&](Hkx::ExtractedMesh& m, const char* label, float r, float g, float b, float alpha) {
        if (m.vertices.empty() || m.indices.empty()) return;
        gl_viewport::RenderMesh rm;
        rm.color[0] = r; rm.color[1] = g; rm.color[2] = b; rm.color[3] = alpha;
        rm.wireColor[0] = r; rm.wireColor[1] = g; rm.wireColor[2] = b;
        rm.label = label + m.label;
        rm.vertices = std::move(m.vertices);
        rm.indices = std::move(m.indices);
        out.push_back(std::move(rm));
    };
    for (auto& m : Hkx::extractCollisionShapes(file)) add(m, "HKX collision: ", 1.0f, 0.45f, 0.2f, 0.4f);
    for (auto& m : Hkx::extractGeometry(file).meshes)
        if (m.isSceneMesh) add(m, "HKX scene mesh, no collision: ", 0.6f, 0.6f, 0.65f, 0.15f);
    return out;
}

} // namespace model_tools
