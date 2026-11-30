#pragma once

struct DxcCompiler
{
    IDxcCompiler3* dxcCompiler = nullptr;

    DxcCompiler();
    ~DxcCompiler();

    // banjo-nx: deko3d = SPIR-V for the deko3d renderer (docs/deko3d-renderer.md): -DBANJO_DEKO3D, D3D clip space
    // (no -fvk-invert-y).
    IDxcBlob* compile(const std::string& shaderSource, bool compilePixelShader, bool compileLibrary, bool compileSpirv,
                      bool deko3d = false);

    // fable2-nx (2026-11-30, hardware tessellation): a hull or domain shader (or a plain vertex shader) from its entry
    // point, never as a library. For SPIR-V the domain stage is the last before the rasterizer: it takes -fvk-invert-y
    // as a vertex shader does (not for deko3d).
    enum class Stage { Vertex, Hull, Domain };
    IDxcBlob* compileStage(const std::string& shaderSource, Stage stage, const wchar_t* entry, bool compileSpirv,
                           bool deko3d = false);
};
