#pragma once

#include "files/ifile.h"
#include <filesystem>
#include <string>

/// A buffer's file that is only in memory, for as long as medit runs: it can
/// be edited, and "saving" keeps it there. The lounge of a shared session
/// (docs/collaboration-design.md).
class MemoryFile : public IFile {
public:
    explicit MemoryFile(std::string title)
        : _path{"tmp:/" + title}
        , _title{std::move(title)} {}

    /// "lounge": shown as the buffer's name
    const std::string &title() const {
        return _title;
    }

    void load(Buffer &) override {}
    bool save(const Buffer &) override {
        return true; // It stays in memory
    }
    std::string representation() const override {
        return _path.string();
    }
    std::filesystem::path path() const override {
        return _path;
    }

private:
    void rename(std::filesystem::path to) override {
        _path = std::move(to);
    }

    std::filesystem::path _path;
    std::string _title;
};
