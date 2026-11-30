#pragma once

#include <cstddef>
#include <string>

/// Sharing the running medit with others (share, stop_sharing;
/// docs/collaboration-design.md). Implemented where the users are (main);
/// none where sharing is not possible (in a browser). The GUI thread only.
class ISharing {
public:
    ISharing() = default;
    ISharing(const ISharing &) = delete;
    ISharing &operator=(const ISharing &) = delete;
    virtual ~ISharing() = default;

    /// Starts serving this session, `host` (a user's id) letting others in.
    /// @return what to tell the host: the address, or why it failed
    virtual std::string share(size_t host) = 0;

    /// Stops serving and disconnects those who came through it.
    /// @return what to tell
    virtual std::string stopSharing() = 0;

    virtual bool isSharing() const = 0;
};
