// object2usd — Compose a whole LU object into a single USD stage.
//
// Phase 4 of the USD content-authoring bridge: gather an object's model, its
// full animation set and its collision into one USD, driven either by a KFM
// animation manifest or by a CDClient LOT. See lu-assets/src/usd/object_to_usd.h.

#include "netdevil/archive/vfs/vfs.h"
#include "netdevil/database/cdclient/cdclient.h"
#include "usd/object_to_usd.h"

#include <cstdio>
#include <cstdlib>
#include <string>

namespace {

void usage(const char* a0) {
    std::fprintf(stderr,
        "Usage:\n"
        "  %s --kfm <res-path.kfm> --client-root <dir> [out.usda]\n"
        "  %s --lot <id> --cdclient <db.sqlite> --client-root <dir> [out.usda]\n"
        "\n"
        "  Composes a model + its animations (+ collision) into one USD stage.\n"
        "  --client-root is the packed or unpacked client directory (VFS root).\n"
        "  --max-anims N  cap animation clips (a minifig has ~1100, which can\n"
        "                 overwhelm an interactive DCC viewport). --no-anims skips\n"
        "                 animation entirely.\n",
        a0, a0);
}

} // namespace

int main(int argc, char** argv) {
    std::string kfm, cdb, client_root, out;
    int32_t lot = -1;
    bool have_lot = false;
    lu::assets::ObjectToUsdOptions options;

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--kfm" && i + 1 < argc) kfm = argv[++i];
        else if (a == "--lot" && i + 1 < argc) { lot = std::atoi(argv[++i]); have_lot = true; }
        else if (a == "--cdclient" && i + 1 < argc) cdb = argv[++i];
        else if (a == "--client-root" && i + 1 < argc) client_root = argv[++i];
        else if (a == "--max-anims" && i + 1 < argc) options.max_animations = std::atoi(argv[++i]);
        else if (a == "--no-anims") options.include_animation = false;
        else if (a == "-h" || a == "--help") { usage(argv[0]); return 0; }
        else if (out.empty()) out = a;
    }

    if (client_root.empty() || (kfm.empty() && !have_lot)) {
        usage(argv[0]);
        return 1;
    }

    lu::assets::Vfs vfs;
    if (!vfs.init(client_root)) {
        std::fprintf(stderr, "error: cannot open client root: %s\n", client_root.c_str());
        return 1;
    }

    if (out.empty()) {
        out = have_lot ? ("lot_" + std::to_string(lot) + ".usda")
                       : (kfm.substr(kfm.find_last_of("/\\") + 1) + ".usda");
    }

    try {
        if (have_lot) {
            lu::assets::CdClient cd;
            if (!cd.open(cdb)) {
                std::fprintf(stderr, "error: cannot open cdclient: %s\n", cdb.c_str());
                return 1;
            }
            lu::assets::object_from_lot(lot, cd, vfs, out, options);
        } else {
            lu::assets::object_from_kfm(kfm, vfs, out, options);
        }
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }

    std::printf("Wrote %s\n", out.c_str());
    return 0;
}
