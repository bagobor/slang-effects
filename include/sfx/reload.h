// sfx_reload: a package that follows its Slang source. Links sfx_cook, so
// Slang: for development builds; shipping builds load cooked packages.
#pragma once

#include "sfx/cook.h"
#include "sfx/package.h"

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace sfx {

// Cooks `options` once in the constructor, then watches the source and every
// file the last good cook read (imports, includes) and cooks again on a
// worker thread when one of them changes. `options.source` is ignored: the
// source is always read from `options.path`. The result is handed over on the
// caller's thread by poll() or wait():
//
//   sfx::Reloader shaders(options);
//   if (!shaders.package()) report(shaders.errors());
//   ...once a frame:
//   if (auto change = shaders.poll()) {
//       if (change->ok) rebuildPipelines(*shaders.package());  // after the GPU is idle
//       else report(change->errors);                            // old package stays
//   }
//
// Files are compared by modification time and size, polled every `interval`;
// a change is cooked once the files have stayed the same for one interval, so
// an editor's save in several writes is cooked once. A missing source (an
// editor replacing it) is waited for, not reported; a missing import is a
// change. On file systems with coarse times (HFS+, FAT, some network shares)
// an edit that keeps the size within the same tick is not seen. After a failed
// cook the .slang files next to the source and in `includeDirs` are watched
// too, since Slang does not say which import broke.
class Reloader {
public:
    struct Change {
        bool ok = false;                    // a new package is in package()
        std::vector<Diagnostic> errors;     // why not, when !ok
        std::vector<std::string> warnings;  // Slang warnings of a good cook
    };

    explicit Reloader(CookOptions options,
                      std::chrono::milliseconds interval = std::chrono::milliseconds(100));
    ~Reloader();
    Reloader(const Reloader&) = delete;
    Reloader& operator=(const Reloader&) = delete;

    // The last good package; null while no cook has succeeded. Valid until the
    // next poll() or wait() that returns ok.
    const Package* package() const { return package_ ? &*package_ : nullptr; }
    // The diagnostics of the constructor's cook when it failed.
    const std::vector<Diagnostic>& errors() const { return initialErrors_; }
    // Good packages so far, the constructor's included.
    uint64_t generation() const { return generation_; }
    // The files watched: the source and what the cooks read.
    std::vector<std::string> watched() const;

    // A finished cook since the last call, or nullopt. Does not block.
    std::optional<Change> poll();
    // Blocks until a cook finishes or `timeout` passes.
    std::optional<Change> wait(std::chrono::milliseconds timeout);

private:
    struct Stamp {
        bool exists = false;
        std::filesystem::file_time_type time{};
        std::uintmax_t size = 0;
        bool operator==(const Stamp&) const = default;
    };
    using Stamps = std::map<std::string, Stamp>;

    static Stamps stampFiles(const std::vector<std::string>& files);
    std::vector<std::string> watchList(const CookResult& r, const std::vector<std::string>& previous) const;
    void stampNew(const std::vector<std::string>& files, std::filesystem::file_time_type cookStart);
    void run();
    std::optional<Change> take(std::unique_lock<std::mutex>& lock);

    const CookOptions options_;
    const std::chrono::milliseconds interval_;

    // Caller's thread only.
    std::optional<Package> package_;
    std::vector<Diagnostic> initialErrors_;
    uint64_t generation_ = 0;

    // Shared with the worker, under mutex_.
    mutable std::mutex mutex_;
    std::condition_variable wake_;  // the worker: stop
    std::condition_variable done_;  // the caller: a cook finished
    bool stop_ = false;
    std::vector<std::string> files_;
    std::optional<CookResult> pending_;  // a finished cook not yet taken

    Stamps cooked_;  // the worker's: the files as they were at the last cook

    std::thread worker_;
};

}  // namespace sfx
