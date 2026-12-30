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

struct PetReserveOption {
    std::uint64_t key = 0; // 非零时是服务端确认的本次随身宠物租约。
    bool selected = false;
};

struct RosterPet {
    int slot = -1;
    std::wstring name;
    bool ready = false;
    bool reserve = false;
    int rank = 0;
    int linkLearned = -1, linkRank = 0;
};

struct RosterMember {
    int id = -1;
    std::wstring name;
    bool mine = false;
    bool mercenary = false;
    bool active = false;
    int capacity = 0;
    int quota = 0;
    int training = -1, next = 0, missing = 0;
    std::vector<RosterPet> pets;
    int linkLearned = -1, linkRank = 0;
};

struct Roster {
    std::uint64_t token = 0;
    bool leader = false;
    std::vector<RosterMember> members;
    int selected = 0;
    bool trainingView = false, dirty = false;
};

struct LinkConsentState {
    int target = -1; // 本场最新请求，未收到回显时连续点选也不会覆盖另一项开关。
    bool localParty = false;
    std::uint64_t waitUntil = 0;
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
        std::array<int,5> petTraits{}; // 随身宠物原始槽位，不含人物。
        std::array<std::wstring_view,5> petRelations{}; // 只引用本地六档静态名称，空表示未确认。
        std::array<PetReserveOption,5> petReserve{};
        std::array<bool,5> petNameConfirmed{}; // 原槽完整主属性包已确认两个名字字段。
        bool petBondRefreshPending = false; // 变档通知后的重查也应在战中按原节流补发。
        int pendingReserveSlot = -1;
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
    bool rosterAvailable = false;
    bool rosterLoading = false;
    bool rosterSaving = false;
    int trainingMember = -1; // 学习后回读仍停在本人或当前佣兵。
    std::uint64_t rosterRequestedAt = 0;
    std::optional<Roster> roster; // 仅当前窗口的草稿。提交后必须再读服务端确认表。
    bool acknowledgeExit = false;
    LinkConsentState linkConsent;
    // 转场中收到开战时只记本连接的租约，回图后按该租约重取带地形的当前帧。
    struct DeferredOpening {
        std::uint64_t lease = 0;
        std::uint64_t connection = 0;
        std::uint64_t requestedAt = 0;
    } deferredOpening;
    SnapshotParts parts;
    SnapshotParts arcaneParts;
    SnapshotParts fieldTacticsParts;
    std::optional<Snapshot> fieldTactics;
    std::uint64_t fieldTacticsRequestedAt = 0;
    std::uint64_t fieldTacticsRevision = 0;
    bool fieldTacticsPending = false;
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
bool RequestRoster(session::ClientSession& session);
bool RequestFieldTactics(session::ClientSession& session);
bool SaveRoster(session::ClientSession& session);
bool LearnLink(session::ClientSession& session, int member, int slot);
bool SetPetReserve(session::ClientSession& session, int slot, std::uint64_t key, bool selected);
bool UnifiedAilmentsActive(session::ClientSession& session);
void InvalidateStatusResistances(session::ClientSession& session);

// 登出、重连、断线及世界退出清理网络状态，原生窗口由场景收尾。
void ResetProtocol(session::ClientSession& session) noexcept;

} // namespace cg::tactical
