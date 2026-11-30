#include "files/restrictedfilesystem.h"
#include <algorithm>

namespace {

std::filesystem::path resolved(const std::filesystem::path &path) {
    auto error = std::error_code{};
    auto absolute = std::filesystem::absolute(path, error);
    if (error) {
        return {};
    }
    auto result = std::filesystem::weakly_canonical(absolute, error);
    return error ? absolute.lexically_normal() : result;
}

} // namespace

RestrictedFileSystem::RestrictedFileSystem(
    IFileSystem &inner,
    std::vector<std::filesystem::path> roots,
    std::vector<std::filesystem::path> denied)
    : _inner{inner} {
    for (auto &root : roots) {
        if (auto r = resolved(root); !r.empty()) {
            _roots.push_back(std::move(r));
        }
    }
    for (auto &path : denied) {
        if (auto d = resolved(path); !d.empty()) {
            _denied.push_back(std::move(d));
        }
    }
}

bool RestrictedFileSystem::allows(const Path &path) const {
    const auto file = resolved(path);
    if (file.empty()) {
        return false;
    }
    auto under = [&](const auto &directory) {
        const auto relative = file.lexically_relative(directory);
        return !relative.empty() && !relative.is_absolute() &&
               *relative.begin() != "..";
    };
    return std::none_of(_denied.begin(), _denied.end(), under) &&
           std::any_of(_roots.begin(), _roots.end(), under);
}

std::optional<std::string> RestrictedFileSystem::read(const Path &path) {
    if (!allows(path)) {
        return std::nullopt;
    }
    return _inner.read(path);
}

bool RestrictedFileSystem::write(const Path &path, std::string_view content) {
    return allows(path) && _inner.write(path, content);
}

bool RestrictedFileSystem::rename(const Path &from, const Path &to) {
    return allows(from) && allows(to) && _inner.rename(from, to);
}

bool RestrictedFileSystem::removeFile(const Path &path) {
    return allows(path) && _inner.removeFile(path);
}

FileInfo RestrictedFileSystem::stat(const Path &path) {
    if (!allows(path)) {
        return {}; // Outside: as if it was not there
    }
    return _inner.stat(path);
}

std::vector<Path> RestrictedFileSystem::list(const Path &root,
                                             const ListFilter &filter) {
    if (!allows(root)) {
        return {};
    }
    auto files = _inner.list(root, filter);
    // A link inside may lead outside.
    std::erase_if(files, [this](const auto &file) { return !allows(file); });
    return files;
}
