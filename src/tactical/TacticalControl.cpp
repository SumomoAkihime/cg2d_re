#include "cg/tactical/TacticalControl.hpp"
#include "cg/tactical/TacticalBattleControls.hpp"

#include "cg/core/m_log.hpp"
#include "cg/platform/Startup.hpp"
#include "cg/session/ClientHost.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <filesystem>
#include <iterator>
#include <tuple>
#include <utility>

namespace cg::tactical {
namespace {

constexpr std::uint64_t kSyncIntervalMs = 1000;

std::filesystem::path ModePath()
{
    return std::filesystem::path(platform::gDataPath) / L"TacticalControl.txt";
}

void SaveMode(ControlMode mode)
{
    const auto path = ModePath();
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    if (error) {
        m_log_iw(L"无法创建战斗集中操作设置目录，错误 %d。", error.value());
        return;
    }
    auto* file = _wfopen(path.c_str(), L"wb");
    if (file == nullptr) {
        m_log_iw(L"无法保存战斗集中操作设置，错误 %d。", errno);
        return;
    }
    // 单个 UTF-8 ASCII 数字，依次为队长优先、首个参战页和关闭。
    const bool written = std::fputc('0' + static_cast<int>(mode), file) != EOF;
    if (std::fclose(file) != 0 || !written) m_log_iw(L"战斗集中操作设置写入失败。");
}

std::optional<ControlIdentity> CurrentIdentity(session::ClientHost& host, session::ClientSession& session) noexcept
{
    auto& battle = session.Tactical();
    auto& connection = session.Connection();
    if (!battle.latest || battle.ending || battle.latest->leftBattle || !TacticalRoleReady(session)) return {};
    const auto& snapshot = *battle.latest;
    const auto* owner = FindUnit(snapshot, snapshot.owner);
    if (!owner || owner->enemy || owner->escaped || owner->id != owner->owner) return {};
    const auto entry = std::ranges::find_if(host.Sessions(), [&](const auto& candidate) {
        return candidate.initialized && &candidate.session == &session;
    });
    if (entry == host.Sessions().end()) return {};
    return ControlIdentity{entry->id, connection.Id(), session.TacticalProtocol().bindingEpoch,
        snapshot.owner, snapshot.serverInstance, snapshot.lease};
}

int TeamOf(const ControlIdentity& identity)
{
    return identity.owner / (kBattleSlots / 2);
}

bool HasLocalParty(const std::vector<ControlIdentity>& members)
{
    return members.size() >= 2 && std::ranges::any_of(members, [&](const auto& member) {
        return member.owner != members.front().owner;
    });
}

session::ClientSession* CurrentMember(session::ClientHost& host, const ControlIdentity& identity) noexcept
{
    auto* member = host.FindSession(identity.sessionId);
    return member && CurrentIdentity(host, *member) == identity ? member : nullptr;
}

auto Progress(const Snapshot& snapshot)
{
    return std::tie(snapshot.wave, snapshot.revision, snapshot.sequence, snapshot.now);
}

bool Synchronized(const Snapshot& presentation, const Snapshot& source)
{
    return presentation.serverInstance == source.serverInstance && presentation.lease == source.lease
        && presentation.wave == source.wave && presentation.sequence == source.sequence
        && presentation.revision == source.revision && presentation.active == source.active;
}

bool TextEditing(const session::ClientSession& presentation)
{
    const auto& ui = presentation.UiFrame();
    return ui.focusedInput.winId >= 0 || !ui.ime.composition.empty() || ui.ime.candidateList != nullptr
        || ui.pointerDragReserved || ui.extension.dragOwner >= 0 || ui.tacticalHud.chatExpanded;
}

} // namespace

std::optional<ControlIdentity> GetControlIdentity(session::ClientSession& session) noexcept
{
    return CurrentIdentity(cg::session::GetClientHost(), session);
}

ControlContext ResolveControl(session::ClientSession& presentation) noexcept
{
    auto& host = session::GetClientHost();
    return host.TacticalControl().Resolve(host, presentation);
}

bool RequestReturnToController(session::ClientSession& presentation) noexcept
{
    auto& host = session::GetClientHost();
    return host.TacticalControl().RequestReturn(host, presentation);
}

void ControlCoordinator::LoadMode()
{
    const auto path = ModePath();
    auto* file = _wfopen(path.c_str(), L"rb");
    if (file == nullptr) {
        if (errno != ENOENT) m_log_iw(L"无法读取战斗集中操作设置，错误 %d。", errno);
        return;
    }
    const int value = std::fgetc(file);
    const bool valid = std::fgetc(file) == EOF && std::ferror(file) == 0
        && value >= '0' && value <= '0' + static_cast<int>(ControlMode::Disabled);
    std::fclose(file);
    if (valid) mode_ = static_cast<ControlMode>(value - '0');
}

ControlContext ControlCoordinator::Resolve(session::ClientHost& host, session::ClientSession& presentation) const noexcept
{
    ControlContext result;
    result.presentationSession = &presentation;
    result.modeEpoch = modeEpoch_;
    const auto identity = CurrentIdentity(host, presentation);
    if (!identity) return result;
    result.controllerId = identity->sessionId;
    const auto& showing = *presentation.Tactical().latest;
    result.controllerName = FindUnit(showing, showing.owner)->name;
    const auto group = std::ranges::find_if(groups_, [&](const auto& candidate) {
        return candidate.serverInstance == identity->serverInstance && candidate.lease == identity->lease
            && candidate.team == TeamOf(*identity);
    });
    if (mode_ == ControlMode::Disabled || group == groups_.end() || !HasLocalParty(group->members)) {
        result.commandSession = &presentation;
        result.synchronized = true;
        return result;
    }

    result.centralized = true;
    result.controllerId = 0;
    const auto controller = std::ranges::find(group->members, group->controllerId, &ControlIdentity::sessionId);
    auto* controllerSession = controller == group->members.end() ? nullptr : CurrentMember(host, *controller);
    result.isController = controllerSession == &presentation;
    result.controllerName = {};
    if (controllerSession) {
        result.controllerId = group->controllerId;
        const auto& snapshot = *controllerSession->Tactical().latest;
        result.controllerName = FindUnit(snapshot, snapshot.owner)->name;
    }
    if (!result.isController) return result;

    const auto* active = FindUnit(showing, showing.active);
    if (!active || active->enemy || active->escaped || active->hp <= 0) return result;
    for (const auto& member : group->members) {
        if (member.owner != active->owner) continue;
        auto* owningSession = CurrentMember(host, member);
        if (!owningSession) continue;
        if (result.commandSession) { // 异常的重复角色归属不能用会话顺序决定发送连接。
            result.commandSession = nullptr;
            return result;
        }
        result.commandSession = owningSession;
    }
    if (result.commandSession) {
        result.synchronized = Synchronized(showing, *result.commandSession->Tactical().latest);
    }
    return result;
}

bool ControlCoordinator::RequestReturn(session::ClientHost& host, session::ClientSession& presentation) noexcept
{
    if (host.CurrentSession() != &presentation) return false;
    const auto context = Resolve(host, presentation);
    if (!context.centralized || context.isController || context.controllerId == 0) return false;
    returnRequest_ = CurrentIdentity(host, presentation);
    return returnRequest_.has_value();
}

void ControlCoordinator::Refresh(session::ClientHost& host, bool canAutoFocus, std::uint64_t now)
{
    const auto pending = std::exchange(pendingMode_, std::nullopt);
    const bool modeChanged = pending && *pending != mode_;
    if (modeChanged) {
        mode_ = *pending;
        ++modeEpoch_;
        SaveMode(mode_);
    }
    const auto requested = std::exchange(returnRequest_, std::nullopt);
    const auto currentId = host.CurrentId();
    const bool switched = std::exchange(manualSelection_, false)
        || (previousCurrent_ != 0 && previousCurrent_ != currentId);

    // 已入场成员的相对次序保留，重新绑定角色的分页重新加入。
    for (auto& group : groups_) {
        if (!group.established) group.members.clear();
        else std::erase_if(group.members, [&](const auto& member) { return !CurrentMember(host, member); });
    }
    for (auto& entry : host.Sessions()) {
        if (!entry.initialized) continue;
        const auto identity = CurrentIdentity(host, entry.session);
        if (!identity || identity->serverInstance.front() == '\0') continue;
        const int team = TeamOf(*identity);
        auto group = std::ranges::find_if(groups_, [&](const auto& candidate) {
            return candidate.serverInstance == identity->serverInstance && candidate.lease == identity->lease
                && candidate.team == team;
        });
        if (group == groups_.end()) {
            groups_.push_back({});
            group = std::prev(groups_.end());
            group->serverInstance = identity->serverInstance;
            group->lease = identity->lease;
            group->team = team;
        }
        if (std::ranges::find(group->members, *identity) == group->members.end()) group->members.push_back(*identity);
    }
    std::erase_if(groups_, [](const auto& group) { return group.members.empty(); });

    std::uint64_t focus = 0;
    for (auto& group : groups_) {
        const auto previousController = group.controllerId;
        group.controllerId = group.members.front().sessionId;
        if (!group.established && switched) {
            group.autoFocusSuppressed |= std::ranges::any_of(group.members, [&](const auto& member) {
                return member.sessionId == currentId || member.sessionId == previousCurrent_;
            });
        }
        if (!HasLocalParty(group.members)) continue;
        if (mode_ == ControlMode::LeaderFirst) {
            const Snapshot* newest = nullptr;
            for (const auto& member : group.members) {
                const auto& snapshot = *host.FindSession(member.sessionId)->Tactical().latest;
                if (!newest || Progress(snapshot) > Progress(*newest)) newest = &snapshot;
            }
            const auto leader = std::ranges::find(group.members, newest->leader, &ControlIdentity::owner);
            if (leader != group.members.end()) group.controllerId = leader->sessionId;
        }
        if (group.established && mode_ != ControlMode::Disabled && group.controllerId != previousController) {
            const auto previous = std::ranges::find(group.members, previousController, &ControlIdentity::sessionId);
            const auto current = std::ranges::find(group.members, group.controllerId, &ControlIdentity::sessionId);
            auto* from = previous != group.members.end() ? CurrentMember(host, *previous) : nullptr;
            auto* to = CurrentMember(host, *current);
            // 只在同场、同队且双方角色绑定仍有效时交接自动状态。指令队列仍属于原连接。
            if (from && to && from->GetBattleAutomation() != session::BattleAutomation::Stopped)
                to->SetBattleAutomation(from->GetBattleAutomation());
        }
        if (!group.established) {
            group.established = true;
            const auto current = std::ranges::find(group.members, currentId, &ControlIdentity::sessionId);
            if (mode_ != ControlMode::Disabled && !modeChanged && canAutoFocus && !group.autoFocusSuppressed
                && current != group.members.end() && currentId != group.controllerId
                && !TextEditing(*host.CurrentSession())) focus = group.controllerId;
        }
    }

    if (requested && !switched && currentId == requested->sessionId) {
        if (auto* member = CurrentMember(host, *requested)) {
            const auto context = Resolve(host, *member);
            if (context.centralized && !context.isController && context.controllerId != 0) {
                focus = context.controllerId;
            }
        }
    }
    if (focus != 0) static_cast<void>(host.SelectSession(focus));
    previousCurrent_ = host.CurrentId();

    if (mode_ == ControlMode::Disabled) return;
    for (auto& group : groups_) {
        if (now < group.nextSync || !HasLocalParty(group.members)) continue;
        const auto controller = std::ranges::find(group.members, group.controllerId, &ControlIdentity::sessionId);
        auto* presentation = CurrentMember(host, *controller);
        if (!presentation) continue;
        const auto context = Resolve(host, *presentation);
        if (!context.commandSession || context.synchronized) continue;
        auto& source = *context.commandSession;
        const auto& showing = *presentation->Tactical().latest;
        const auto& actual = *source.Tactical().latest;
        group.nextSync = now + kSyncIntervalMs;
        RequestSync(Progress(actual) <= Progress(showing) ? source : *presentation);
    }
}

} // namespace cg::tactical
