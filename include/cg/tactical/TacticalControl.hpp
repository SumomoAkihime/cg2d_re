#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace cg::session { class ClientHost; class ClientSession; }

namespace cg::tactical {

enum class ControlMode { LeaderFirst, FirstParticipant, Disabled };

struct ControlIdentity {
    std::uint64_t sessionId = 0;
    std::uint64_t connectionId = 0;
    std::uint64_t bindingEpoch = 0;
    int owner = -1;
    std::array<char, 32> serverInstance {};
    std::uint64_t lease = 0;

    bool operator==(const ControlIdentity&) const = default;
};

struct ControlContext {
    session::ClientSession* presentationSession = nullptr;
    session::ClientSession* commandSession = nullptr;
    std::uint64_t controllerId = 0;
    std::wstring_view controllerName;
    std::uint64_t modeEpoch = 0;
    bool centralized = false;
    bool isController = true;
    bool synchronized = false;
};

std::optional<ControlIdentity> GetControlIdentity(session::ClientSession& session) noexcept;
ControlContext ResolveControl(session::ClientSession& presentation) noexcept;
bool RequestReturnToController(session::ClientSession& presentation) noexcept;

class ControlCoordinator final {
public:
    void LoadMode();
    ControlMode Mode() const noexcept { return mode_; }
    void RequestMode(ControlMode mode) noexcept { pendingMode_ = mode; }
    void NoteSessionSelection() noexcept { manualSelection_ = true; }
    void Refresh(session::ClientHost& host, bool canAutoFocus, std::uint64_t now);
    ControlContext Resolve(session::ClientHost& host, session::ClientSession& presentation) const noexcept;
    bool RequestReturn(session::ClientHost& host, session::ClientSession& presentation) noexcept;

private:
    struct Group {
        std::array<char, 32> serverInstance {};
        std::uint64_t lease = 0;
        int team = 0;
        std::vector<ControlIdentity> members;
        std::uint64_t controllerId = 0;
        std::uint64_t nextSync = 0;
        bool established = false;
        bool autoFocusSuppressed = false;
    };

    ControlMode mode_ = ControlMode::LeaderFirst;
    std::optional<ControlMode> pendingMode_;
    std::optional<ControlIdentity> returnRequest_;
    std::vector<Group> groups_;
    std::uint64_t modeEpoch_ = 0;
    std::uint64_t previousCurrent_ = 0;
    bool manualSelection_ = false;
};

} // namespace cg::tactical
