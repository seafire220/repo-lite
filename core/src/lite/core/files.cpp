#include "lite/core/files.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

namespace lite::core::files {

namespace {

bool read_plain(const std::string& path, std::string& out) {
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    out.clear();
    char buffer[4096];
    for (size_t n; (n = std::fread(buffer, 1, sizeof buffer, f)) > 0;) out.append(buffer, n);
    const bool ok = !std::ferror(f);
    std::fclose(f);
    return ok;
}

bool is_file(const std::string& path) {
    struct stat st{};
    return ::stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

}  // namespace

bool read(const std::string& path, std::string& out) {
    // The file; or, after a power cut part-way through replacing it, the new version (written whole before the old
    // was moved aside) or else the old one.
    if (is_file(path)) return read_plain(path, out);
    if (is_file(path + ".new")) return read_plain(path + ".new", out);
    return is_file(path + ".old") && read_plain(path + ".old", out);
}

bool write(const std::string& path, std::string_view data) {
    const std::string fresh = path + ".new", old = path + ".old";
    std::FILE* f = std::fopen(fresh.c_str(), "wb");
    if (!f) return false;
    bool ok = std::fwrite(data.data(), 1, data.size(), f) == data.size() && std::fflush(f) == 0 &&
              ::fsync(fileno(f)) == 0;
    ok = std::fclose(f) == 0 && ok;
    if (!ok) {
        std::remove(fresh.c_str());
        return false;
    }
    if (is_file(path)) {
        std::remove(old.c_str());
        if (std::rename(path.c_str(), old.c_str()) != 0) return false;
    }
    if (std::rename(fresh.c_str(), path.c_str()) != 0) return false;
    std::remove(old.c_str());
    return true;
}

bool append(const std::string& path, std::string_view data) {
    std::FILE* f = std::fopen(path.c_str(), "ab");
    if (!f) return false;
    bool ok = std::fwrite(data.data(), 1, data.size(), f) == data.size() && std::fflush(f) == 0 &&
              ::fsync(fileno(f)) == 0;
    return std::fclose(f) == 0 && ok;
}

bool exists(const std::string& path) { return is_file(path) || is_file(path + ".new") || is_file(path + ".old"); }

std::string stamp(const std::string& path) {
    for (const std::string& p : {path, path + ".new", path + ".old"}) {   // in the order read() looks
        struct stat st{};
        if (::stat(p.c_str(), &st) == 0 && S_ISREG(st.st_mode))
            return std::to_string(static_cast<long long>(st.st_size)) + "/" + std::to_string(static_cast<long long>(st.st_mtime));
    }
    return "";
}

bool remove(const std::string& path) {
    bool any = false;
    for (const std::string& p : {path, path + ".new", path + ".old"}) any = std::remove(p.c_str()) == 0 || any;
    return any;
}

bool make_dirs(const std::string& path) {
    if (path.empty()) return false;
    for (size_t at = 1; at <= path.size(); ++at) {
        if (at < path.size() && path[at] != '/') continue;
        const std::string part = path.substr(0, at);
        struct stat st{};
        if (::stat(part.c_str(), &st) == 0) {
            if (!S_ISDIR(st.st_mode)) return false;
            continue;
        }
        if (::mkdir(part.c_str(), 0755) != 0 && errno != EEXIST) return false;
    }
    return true;
}

bool is_dir(const std::string& path) {
    struct stat st{};
    return ::stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

bool rename(const std::string& from, const std::string& to) { return std::rename(from.c_str(), to.c_str()) == 0; }

bool remove_tree(const std::string& path) {
    struct stat st{};
#if defined(ESP_PLATFORM)
    if (::stat(path.c_str(), &st) != 0) return false;   // FAT has no links
#else
    if (::lstat(path.c_str(), &st) != 0) return false;   // a link is removed, never followed
#endif
    if (!S_ISDIR(st.st_mode)) return std::remove(path.c_str()) == 0;
    for (const auto& name : list(path)) remove_tree(join(path, name));
    return ::rmdir(path.c_str()) == 0;
}

std::vector<std::string> list(const std::string& dir) {
    std::vector<std::string> out;
    DIR* d = ::opendir(dir.c_str());
    if (!d) return out;
    while (const dirent* e = ::readdir(d)) {
        const std::string name = e->d_name;
        if (name != "." && name != "..") out.push_back(name);
    }
    ::closedir(d);
    std::sort(out.begin(), out.end());
    return out;
}

std::string join(const std::string& dir, const std::string& name) {
    if (dir.empty()) return name;
    return dir.back() == '/' ? dir + name : dir + "/" + name;
}

}  // namespace lite::core::files
