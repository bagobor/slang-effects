#include "sfx/reload.h"

#include <algorithm>
#include <system_error>

namespace sfx {

namespace fs = std::filesystem;

namespace {
// The reloader follows the file, so source text given with the options would
// never change: drop it.
CookOptions fromFile(CookOptions options) {
    options.source.clear();
    return options;
}
}  // namespace

Reloader::Reloader(CookOptions options, std::chrono::milliseconds interval)
    : options_(fromFile(std::move(options))), interval_(interval) {
    // Stamped before cooking: a save during the cook is then a change.
    cooked_ = stampFiles({options_.path});
    CookResult r = cook(options_);
    files_ = watchList(options_.path, r);
    for (const auto& [file, stamp] : stampFiles(files_)) cooked_.try_emplace(file, stamp);
    if (r.ok) {
        std::string error;
        package_ = Package::fromMemory(r.package, &error);
        if (package_) ++generation_;
        else initialErrors_.push_back({"SFX900", options_.path, 0, "cooked package does not load: " + error});
    } else {
        initialErrors_ = std::move(r.errors);
    }
    worker_ = std::thread([this] { run(); });
}

Reloader::~Reloader() {
    {
        std::lock_guard lock(mutex_);
        stop_ = true;
    }
    wake_.notify_all();
    worker_.join();
}

std::vector<std::string> Reloader::watched() const {
    std::lock_guard lock(mutex_);
    return files_;
}

Reloader::Stamps Reloader::stampFiles(const std::vector<std::string>& files) {
    Stamps stamps;
    for (const std::string& file : files) {
        Stamp s;
        std::error_code ec;
        s.time = fs::last_write_time(file, ec);
        if (!ec) s.size = fs::file_size(file, ec);
        s.exists = !ec;
        if (!s.exists) s = Stamp{};
        stamps.emplace(file, s);
    }
    return stamps;
}

std::vector<std::string> Reloader::watchList(const std::string& source, const CookResult& r) {
    // Slang lists the source among the dependencies, maybe spelled another
    // way; compare canonical paths.
    std::vector<std::string> files{source};
    std::error_code ec;
    const fs::path canonicalSource = fs::weakly_canonical(source, ec);
    for (const std::string& dep : r.dependencies) {
        const fs::path d = fs::weakly_canonical(dep, ec);
        if (d == canonicalSource) continue;
        if (std::find(files.begin(), files.end(), d.string()) == files.end()) files.push_back(d.string());
    }
    return files;
}

void Reloader::run() {
    Stamps seen;  // the last poll's, to see the files settle
    std::unique_lock lock(mutex_);
    while (!wake_.wait_for(lock, interval_, [this] { return stop_; })) {
        const std::vector<std::string> files = files_;
        lock.unlock();

        const Stamps now = stampFiles(files);
        const bool missing = std::any_of(now.begin(), now.end(), [](const auto& f) { return !f.second.exists; });
        bool changed = false;
        for (const auto& [file, stamp] : now) {
            auto c = cooked_.find(file);
            if (c == cooked_.end() || !(c->second == stamp)) changed = true;
        }
        const bool settled = now == seen;
        seen = now;
        if (missing || !changed || !settled) {
            lock.lock();
            continue;
        }

        CookResult r = cook(options_);
        cooked_ = now;
        // A failed cook lists no dependencies: keep watching the last good
        // cook's files, so fixing an imported module is seen too.
        std::vector<std::string> next = r.ok ? watchList(options_.path, r) : files;
        for (const auto& [file, stamp] : stampFiles(next)) cooked_.try_emplace(file, stamp);

        lock.lock();
        files_ = std::move(next);
        pending_ = std::move(r);
        done_.notify_all();
    }
}

std::optional<Reloader::Change> Reloader::take(std::unique_lock<std::mutex>& lock) {
    if (!pending_) return std::nullopt;
    CookResult result = std::move(*pending_);
    pending_.reset();
    lock.unlock();

    Change change;
    if (result.ok) {
        std::string error;
        if (auto pkg = Package::fromMemory(result.package, &error)) {
            package_ = std::move(pkg);
            ++generation_;
            change.ok = true;
            change.warnings = std::move(result.warnings);
        } else {
            change.errors.push_back({"SFX900", options_.path, 0, "cooked package does not load: " + error});
        }
    } else {
        change.errors = std::move(result.errors);
    }
    return change;
}

std::optional<Reloader::Change> Reloader::poll() {
    std::unique_lock lock(mutex_);
    return take(lock);
}

std::optional<Reloader::Change> Reloader::wait(std::chrono::milliseconds timeout) {
    std::unique_lock lock(mutex_);
    done_.wait_for(lock, timeout, [this] { return pending_.has_value(); });
    return take(lock);
}

}  // namespace sfx
