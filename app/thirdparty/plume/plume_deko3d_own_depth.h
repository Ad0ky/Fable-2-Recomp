// Port 2279 (2026-12-30; the fault seen by devilmc-nx, jetstrike94: its dmc4_depth_overwrite; the cause as port 426 has it, from Theft4-NX): draws
// whose pixel shader gives the depth, and the GPU's Zcull data (the coarse depth it leaves hidden tiles out by). That data follows the
// rasterised depth, which such a draw replaces, and deko3d leaves it to the application. So it is dropped
//  - before such a draw whose depth test lets everything through: held against data made before it, its tiles were left out on the console
//    (Devil May Cry 4's whole-screen pass that puts the scene's kept depth back: a blue picture in a cutscene, only where the old depth was nearer);
//  - before the first other draw behind one: the data still describes the depth of before.
// A whole depth clear gives the GPU new data, right for what stands, and deko3d itself drops it when another depth image is bound: a drop that is
// not needed would cost the next target its culling, up to its next clear. (tools/tests/own_depth_zcull_test.cpp)
#pragma once

namespace plume {
    struct Deko3DOwnDepth {
        bool stale = false;          // such a draw wrote the depth since the data was last dropped or made
        const void *image = nullptr;  // the depth image it wrote (compared, never read)

        // A draw about to be recorded: whether the data has to go first. gives: its pixel shader gives a depth that is written; always: the test.
        bool Draw(bool gives, bool always, const void *depth) {
            const bool drop = gives ? always : stale;
            stale = gives;
            image = depth;
            return drop;
        }
        // Other targets: 'depth' their depth image, null: none (deko3d keeps the data then).
        void Targets(const void *depth) { stale = stale && (!depth || depth == image); }
        void Cleared() { stale = false; }
    };
}
