#pragma once

#include "cg/tactical/TacticalBattle.hpp"
#include "cg/tactical/Arcane.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cg::network { class CgConnection; }

namespace cg::tactical {

// 场外只读资料，不是技能槽或可提交的战斗选项。tech 为 0 时表示施药特性。
inline constexpr int kInterruptGuideTech = -1; // 仅图鉴使用；战斗沿用独立命令。
struct ProfessionGuideEntry {
    int tech, minimumRank, weapon, cp, range, cast, recovery;
    int span; // 单体为零，圆形为直径，直线为负长度。
    Aim aim = Aim::Ally;
    bool move = false;
};

struct ProfessionGuide {
    int rank = 0;
    std::vector<ProfessionGuideEntry> rows;
};

// Cap 和结算回执随连接及角色绑定维护。
struct ProtocolState {
    enum class Recovery { Hp, Mp };
    struct RecoveryVisuals {
        std::uint64_t hpUntil = 0;
        std::uint64_t mpUntil = 0;
        std::uint64_t startedAt = 0;
        std::optional<Recovery> playing;
    };

    struct SnapshotParts {
        std::uint64_t connection = 0;
        std::uint64_t lease = 0;
        std::size_t next = 0;
        std::size_t count = 0;
        std::string text;
    };

    struct StatusResistanceState {
        std::array<std::optional<AilmentResistances>,6> subjects;
        std::array<bool,6> instantDeathKnown{};
        std::array<bool,6> attributeDownKnown{};
        std::array<std::optional<CombatAttributes>,6> attributes;
        std::array<std::optional<CombatDistances>,6> distances;
        std::optional<ProfessionGuide> profession;
        std::uint64_t request = 0;
        std::uint64_t requestedAt = 0;
        bool pending = false;
        bool enabled = false;
        bool dirty = false;
    };
    StatusResistanceState statusResistances;

    std::uint64_t bindingEpoch = 0; // 断线或解除当前角色绑定后作废旧的本地指令路由。
    int capability = 0;
    bool npcDialogueProbeSent = false;
    bool npcDialogueAvailable = false;
    bool acknowledgeExit = false;
    SnapshotParts parts;
    SnapshotParts arcaneParts;
    cg::arcane::State arcane;
    RecoveryVisuals recoveryVisuals;
};

// 原分行之后、旧参数拆分之前消费战棋专用报文。识别到专用头即返回 true。
bool IsProtocolLine(std::string_view line) noexcept;
bool ReceiveProtocolLine(network::CgConnection& connection, std::string_view line);
bool TacticalRoleReady(session::ClientSession& session) noexcept;

// lO 已按原地图包完成回城时，退掉原租约和战棋输入。
void ObserveMapChange(session::ClientSession& session) noexcept;

// 场景提交后登记角色能力，或补发尚未入队的原 eL 回执。
void UpdateProtocol(session::ClientSession& session);

// 只在初次进入及属性窗口可见时请求，窗口内请求间隔至少两秒。
bool RequestStatusResistances(session::ClientSession& session);
bool UnifiedAilmentsActive(session::ClientSession& session);
void InvalidateStatusResistances(session::ClientSession& session);

// 登出、重连、断线及世界退出清理网络状态，原生窗口由场景收尾。
void ResetProtocol(session::ClientSession& session) noexcept;

} // namespace cg::tactical
