#pragma once

// Port 2476 (remember-me-nx, mcmxi, 2026-12-15): dxcompiler.dll crashes now and then on a long run (0xC0000005, another
// shader each time), and the crash lost the work of every shader before it. With BANJO_SPIRV_RESUME=1 and
// BANJO_DEKO3D_SPIRV_DIR set, each shader leaves <stem>.smolv there when it is finished (the bytes the cache file gets;
// written last, under another name first), and a run that is started again takes those and compiles the rest. The files
// made are the same as those of one run without a crash.
//
// Added here: <stem>.try counts the runs that ended while the shader was being compiled. A shader that crashes the
// compiler every time would otherwise end every run at the same place; after kTries it is given up, as one that does not
// compile. The shaders in work on the other threads at that moment are counted too, so one that was caught kAlone times
// is compiled with nothing beside it: from then on only the shader that does it is counted.
//
// The folder must be new for each translator, header and rewrite pass: tools/switch_shaders.ps1 empties it at its start
// and sets the variable only for its own repeats.

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <system_error>
#include <vector>

struct SpirvResume
{
    static constexpr int kAlone = 2;
    static constexpr int kTries = 5;

    std::filesystem::path dir;     // empty: off, nothing is read or written
    std::string mark = ".smolv";  // what a finished shader leaves

    // `mark` ".smolv" for a full run, another name for a run whose cache file is not made.
    void FromEnvironment(const char* what)
    {
        mark = what;
        const char* on = std::getenv("BANJO_SPIRV_RESUME");
        const char* folder = std::getenv("BANJO_DEKO3D_SPIRV_DIR");
        if (on && *on == '1' && folder && *folder)
        {
            dir = folder;
            std::error_code ec;
            std::filesystem::create_directories(dir, ec);
        }
    }

    enum class State { Compile, Finished, GivenUp };

    // One shader's work, from Begin to the end of its scope. Leaving it takes the shader's count away: only a crash
    // leaves one behind.
    class Turn
    {
    public:
        Turn() = default;
        Turn(const Turn&) = delete;
        Turn& operator=(const Turn&) = delete;
        ~Turn()
        {
            if (tries_.empty())
                return;
            std::error_code ec;
            std::filesystem::remove(tries_, ec);
        }

    private:
        friend struct SpirvResume;
        std::shared_lock<std::shared_mutex> beside_;
        std::unique_lock<std::shared_mutex> alone_;
        std::filesystem::path tries_;
    };

    // Before a shader is compiled. Finished: `made` is what an earlier run left of it. GivenUp: see above. Compile: the
    // caller compiles it, with `turn` alive until its files are written, and calls Finish.
    State Begin(const std::string& stem, std::vector<uint8_t>& made, Turn& turn)
    {
        if (dir.empty())
            return State::Compile;
        if (Read(stem, mark.c_str(), made))
            return State::Finished;
        std::vector<uint8_t> tries;
        const int before = Read(stem, ".try", tries) && tries[0] >= '1' && tries[0] <= '9' ? tries[0] - '0' : 0;
        if (before >= kTries)
            return State::GivenUp;
        if (before >= kAlone)
            turn.alone_ = std::unique_lock(room_);
        else
            turn.beside_ = std::shared_lock(room_);
        const char now = char('0' + before + 1);
        turn.tries_ = dir / (stem + ".try");
        WriteWhole(turn.tries_, &now, 1);
        return State::Compile;
    }

    // The shader is finished and its other files are written.
    void Finish(const std::string& stem, const void* made, size_t size) const
    {
        if (!dir.empty() && size)
            WriteWhole(dir / (stem + mark), made, size);
    }

    // A whole file or none: written beside its place, then renamed. False: it is not there.
    static bool WriteWhole(const std::filesystem::path& path, const void* data, size_t size)
    {
        std::filesystem::path part = path;
        part += ".part";
        std::error_code ec;
        std::FILE* file = std::fopen(part.string().c_str(), "wb");
        if (!file)
            return false;
        const bool written = std::fwrite(data, 1, size, file) == size;
        if (std::fclose(file) != 0 || !written)
        {
            std::filesystem::remove(part, ec);
            return false;
        }
        std::filesystem::rename(part, path, ec);
        if (ec)
        {
            std::error_code ignored;
            std::filesystem::remove(part, ignored);
            return false;
        }
        return true;
    }

private:
    bool Read(const std::string& stem, const char* extension, std::vector<uint8_t>& bytes) const
    {
        const std::filesystem::path path = dir / (stem + extension);
        std::error_code ec;
        const uintmax_t size = std::filesystem::file_size(path, ec);
        if (ec || size == 0 || size > (uintmax_t(64) << 20))
            return false;
        std::FILE* file = std::fopen(path.string().c_str(), "rb");
        if (!file)
            return false;
        bytes.resize(size_t(size));
        const bool all = std::fread(bytes.data(), 1, bytes.size(), file) == bytes.size();
        std::fclose(file);
        if (!all)
            bytes.clear();
        return all;
    }

    std::shared_mutex room_;
};
