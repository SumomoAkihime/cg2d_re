#pragma once

#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace cg::session { class ClientSession; }

namespace cg::tactical {

inline constexpr int kBoardWidth = 17;
inline constexpr int kBoardCells = kBoardWidth * kBoardWidth;
inline constexpr int kBattleSlots = 20;

// wire 中的动作编号与服务端 TacticalAction::Kind 对应。
enum class Kind { Wait, Move, Attack, Skill, Interrupt };
enum class Phase { Instant, Cast, Release, Fizzle };
enum class Aim { Enemy, Ally, Ground, Automatic };
enum class Recipients { Enemy, Ally, Self, All, Battlefield };
enum class Preparation { None, Physical, Magic };
enum class Shape { Single, Circle, Line, Fan, All };

struct Area {
    Shape shape = Shape::Single;
    int diameter = 0;
    int width = 0;
    int length = 0;
    int radius = 0;
    bool unitTarget = false;
    bool fromTemplate = false;
    std::optional<std::array<std::vector<std::pair<int, int>>, 8>> offsetsByDirection;
};

struct Timing {
    std::uint64_t at = 0;
    std::uint64_t order = 0;
    std::optional<std::uint64_t> releaseAt;
    std::uint64_t releaseOrder = 0;
};

struct Skill {
    int tech = 0;
    std::wstring name;
    int command = -1;
    int level = 0;
    int effectCommand = -1;
    int range = 0;
    int radius = 0;
    int cast = 0;
    int recovery = 0;
    int push = 0;
    int mp = 0;
    int cp = 0;
    int cpOwner = -1;
    bool mpKnown = false;
    bool cpKnown = false;
    bool free = false;
    bool move = false;
    bool unlimitedRange = false;
    Aim aim = Aim::Enemy;
    Recipients recipients = Recipients::Enemy;
    Preparation prepare = Preparation::None;
    Area area;
};

struct Unit {
    int id = -1; // 原战斗显示位。移动和击退只改变 cell。
    int owner = -1;
    int cell = -1;
    std::wstring name;
    int graphic = 0;
    int hp = 0, maxHp = 0;
    int mp = 0, maxMp = 0;
    int cp = 0, maxCp = 0;
    int range = 0;
    bool enemy = false;
    bool pushImmune = false;
    Timing timing;
    std::vector<Skill> skills;
};

struct Effect {
    int unit = -1;
    int target = -1;
    int cell = -1;
    int origin = -1;
    int direction = -1;
    int tech = 0;
    int command = -1;
    int level = 0;
    int effectCommand = -1;
    int radius = 0;
    Aim aim = Aim::Enemy;
    Recipients recipients = Recipients::Enemy;
    Preparation prepare = Preparation::None;
    Area area;
};

struct Cast : Effect {
    std::uint64_t releaseAt = 0, releaseOrder = 0;
    std::uint64_t nextAt = 0, nextOrder = 0;
};

struct Push {
    int unit = -1;
    int from = -1;
    int to = -1;
};

struct Contact {
    int unit = -1;
    bool hit = false;
};

struct Action : Effect {
    Kind kind = Kind::Wait;
    Phase phase = Phase::Instant;
    std::vector<int> path;
    std::vector<Contact> contacts;
    std::optional<Push> push;
    int interrupted = -1;
};

struct Prediction {
    Timing timing;
    int tech = 0;
    int range = 0;
    int push = 0;
    int cp = 0;
    int mp = 0;
    int cpOwner = -1;
    bool cpKnown = false;
    bool mpKnown = false;
    bool free = false;
    bool unlimitedRange = false;
    bool available = false;
    Aim aim = Aim::Enemy;
    Recipients recipients = Recipients::Enemy;
    Area area;
};

struct Preview {
    Prediction wait, move, attack, interrupt;
    std::vector<Prediction> skills;
};

struct Ground {
    int mapType = 0;
    int mapId = 0;
    int originX = 0;
    int originY = 0;
};

struct Snapshot {
    std::uint64_t lease = 0, sequence = 0, revision = 0, now = 0;
    int owner = -1, active = -1;
    int movement = 0, timeout = 0, remaining = 0;
    bool opening = false;
    std::optional<Ground> ground;
    std::bitset<kBoardCells> blocked;
    std::vector<Unit> units;
    std::vector<Cast> casts;
    std::optional<Preview> preview;
    std::optional<Action> action;
};

struct ControlsState;
struct ViewState;

// 单个连接的战棋状态。latest 用于交互校验，frames 供画面按顺序播放。
struct BattleSession {
    BattleSession();
    ~BattleSession();

    std::optional<Snapshot> latest;
    std::deque<Snapshot> frames;
    std::uint64_t receivedAtMs = 0;
    std::uint64_t closedLease = 0;
    std::wstring feedback;
    bool announced = false;
    bool submitted = false;
    bool ending = false;
    std::unique_ptr<ControlsState> controls;
    std::unique_ptr<ViewState> view;

    [[nodiscard]] bool Active() const noexcept { return latest.has_value() || ending; }
};

// 协议结束和场景切换后释放当前会话的战棋界面状态。
void ResetBattlePresentation(BattleSession& battle) noexcept;

// 由战斗界面提交。目标按动作类型传战斗显示位或棋盘格。
bool SubmitAction(session::ClientSession& session, Kind kind, int target = -1, int tech = 0);
void RequestSync(session::ClientSession& session);

} // namespace cg::tactical
