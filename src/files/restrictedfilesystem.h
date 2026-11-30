#pragma once

#include "files/ifilesystem.h"
#include <filesystem>
#include <vector>

/// Another file system kept to some directories (docs/collaboration-design.md):
/// outside them nothing exists, nothing can be read, and nothing is written,
/// renamed or removed. A path is judged after "..", the working directory
/// and links are resolved, so a link inside that leads outside is outside.
///
/// For the guests of a shared session: their windows' file system. It
/// limits what they ask for; buffers already open stay the core's.
class RestrictedFileSystem : public IFileSystem {
public:
    /// `denied`: never, even inside a root (medit's own settings)
    RestrictedFileSystem(IFileSystem &inner,
                         std::vector<std::filesystem::path> roots,
                         std::vector<std::filesystem::path> denied = {});

    /// Whether `path` is in one of the roots and not in a denied one
    bool allows(const Path &path) const;

    const std::vector<std::filesystem::path> &roots() const {
        return _roots;
    }

    std::optional<std::string> read(const Path &) override;
    bool write(const Path &, std::string_view content) override;
    bool rename(const Path &from, const Path &to) override;
    bool removeFile(const Path &) override;
    FileInfo stat(const Path &) override;
    std::vector<Path> list(const Path &root, const ListFilter &filter) override;

private:
    IFileSystem &_inner;
    std::vector<std::filesystem::path> _roots;  ///< Resolved
    std::vector<std::filesystem::path> _denied; ///< Resolved
};
