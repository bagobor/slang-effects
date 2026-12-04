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
    const auto cookStart = fs::file_time_type::clock::now();
    CookResult r = cook(options_);
    files_ = watchList(r, {options_.path});
    stampNew(files_, cookStart);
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

std::vector<std::string> Reloader::watchList(const CookResult& r, const std::vector<std::string>& previous) const {
    // The source first, as given; the rest canonical, since Slang lists the
    // source among the dependencies, maybe spelled another way.
    std::vector<std::string> files{options_.path};
    std::error_code ec;
    const fs::path canonicalSource = fs::weakly_canonical(options_.path, ec);
    auto add = [&](const fs::path& p) {
        std::error_code e;
        const fs::path c = fs::weakly_canonical(p, e);
        if (e || c.empty() || c == canonicalSource) return;
        if (std::find(files.begin(), files.end(), c.string()) == files.end()) files.push_back(c.string());
    };
    for (const std::string& dep : r.dependencies) add(dep);
    if (!r.ok) {
        // A failed cook lists what it read only when the source itself
        // loaded, never the module that broke. Keep watching the last list,
        // and every .slang file next to the source and in the include
        // folders, so fixing a broken import is seen.
        for (size_t i = 1; i < previous.size(); ++i) add(previous[i]);
        std::vector<fs::path> dirs{fs::path(options_.path).parent_path()};
        for (const std::string& d : options_.includeDirs) dirs.emplace_back(d);
        for (fs::path dir : dirs) {
            if (dir.empty()) dir = ".";
            std::error_code e;
            for (fs::directory_iterator it(dir, e), end; !e && it != end; it.increment(e))
                if (it->path().extension() == ".slang") add(it->path());
        }
    }
    return files;
}

void Reloader::stampNew(const std::vector<std::string>& files, fs::file_time_type cookStart) {
    // A file first watched after a cook may have been saved while it ran,
    // after the cook read it: leave such a file unstamped, so the next poll
    // sees a change.
    for (const auto& [file, stamp] : stampFiles(files))
        if (!cooked_.count(file) && (!stamp.exists || stamp.time < cookStart)) cooked_.emplace(file, stamp);
}

void Reloader::run() {
    Stamps seen;  // the last poll's, to see the files settle
    std::unique_lock lock(mutex_);
    while (!wake_.wait_for(lock, interval_, [this] { return stop_; })) {
        const std::vector<std::string> files = files_;
        lock.unlock();

        const Stamps now = stampFiles(files);
        // A missing source is waited for (an editor replacing it); a missing
        // import is a change, so dropping it from the source still cooks.
        const bool missing = !now.at(files.front()).exists;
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

        const auto cookStart = fs::file_time_type::clock::now();
        CookResult r = cook(options_);
        cooked_ = now;
        std::vector<std::string> next = watchList(r, files);
        stampNew(next, cookStart);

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
