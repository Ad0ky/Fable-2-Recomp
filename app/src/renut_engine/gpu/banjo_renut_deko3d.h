// banjo-nx (2026-10-17): Renut's renderer on plume's deko3d back end (renut_gpu_backend = "deko3d",
// docs/deko3d-renderer.md). The game shaders' GLSL package in the NRO (tools/deko3d_shader_package.py) and the DKSH
// cache of compiled variants on the SD card.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace plume {
struct RenderDevice;
struct RenderShader;
}  // namespace plume
struct ShaderCacheEntry;
struct ShaderVertexInput;
struct ShaderLiteral;

namespace banjo::renut_gpu::deko3d {

// Whether there are game shaders: the installer's package next to the NRO (deko3d_glsl.bin, made from the player's
// files by banjo-nx-installer) or the NRO's own (Switch builds made with one).
bool PackageAvailable();

// banjo-nx (2026-10-22): the shader table (shader_cache.h) of the shaders in the installer's package, offsets into
// inputs and literals; false without one. Renut's FindShaderEntry merges it with the NRO's own table.
bool InstalledShaderTable(std::vector<ShaderCacheEntry> &entries, std::vector<ShaderVertexInput> &inputs,
                          std::vector<ShaderLiteral> &literals);

// The deko3d shader (plume::Deko3DShaderBlob) of a game shader by its container hash, or null (logged once).
std::unique_ptr<plume::RenderShader> CreateGameShader(plume::RenderDevice *device, uint64_t hash);

// fable2-nx (2026-11-27, hardware tessellation, fable2_renut_tess_hw): the tessellation evaluation stage made from a game
// vertex shader's GLSL (its patch prologue fed by the tessellator: the patch from gl_PrimitiveID, the grid point from
// gl_TessCoord), or null; and the patches' vertex stage (one control point each, nothing read).
std::unique_ptr<plume::RenderShader> CreateGameTessEvalShader(plume::RenderDevice *device, uint64_t vs_hash);
std::unique_ptr<plume::RenderShader> CreatePatchVertexShader(plume::RenderDevice *device);

// The boolean specialization constants (ids 1000..1255) a game shader has, as ShaderBoolSpecMask gives them.
bool BoolSpecMask(uint64_t hash, uint32_t mask[8]);

// The DKSH cache next to the NRO (deko3d_shaders.bin): what it holds is read at start; variants the console compiles
// are added to it (written by Save, and by a periodic save while the game runs). Installed into plume before the
// device is made.
void InstallShaderCache();
void SaveShaderCache();

// One line for the renderer's report: compiles, cache hits, memory.
std::string Report();

// sasrt-nx (2026-11-08, sasrt_deko3d_diag_trace; the second GPU round): at each scan-out; with the key, every 600th
// frame's command stream is recorded (plume::Deko3DTraceToken) and logged at the next scan-out.
void TraceFrameBoundary();

}  // namespace banjo::renut_gpu::deko3d
