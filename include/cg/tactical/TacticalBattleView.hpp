#pragma once

#include "cg/tactical/TacticalBattle.hpp"

#include <array>
#include <memory>
#include <vector>

namespace cg::tactical {
namespace craft { struct Playback; }
namespace sora { class NativePlayback; struct NativeInput; }

// 与普通地图单位名称共用字体编号，未配置 14 号时由字体系统回退到 0 号。
inline constexpr std::int8_t kBattleUnitNameFont = 14;

struct ViewPoint {
    float x = 0.0f, y = 0.0f;
};

struct TerrainObjectSprite {
    ViewPoint topLeft;
    ViewPoint size;
    int image;
    float depth;
    bool insideBoard;
};

struct TerrainSample {
    static constexpr int first = -32;
    static constexpr int size = kBoardWidth - 2 * first;
    std::array<std::uint16_t, size * size> tiles {};
    std::array<std::uint16_t, size * size> objects {};
    std::array<std::uint16_t, size * size> attributes {};
    std::array<std::uint16_t, size * size> floorUnderlay {};
    std::vector<TerrainObjectSprite> objectSprites;
};

struct ViewGuard {
    int intended = -1;
    int intendedCell = -1;
    int start = 0;
    int arrive = 0;
    int retreat = 0;
    int end = 0;
    ViewPoint intercept;
    ViewPoint aside;
};

struct ViewContact {
    int unit = -1;
    int cell = -1;
    int direction = 0;
    int pose = 0;
    int start = 0;
    int launch = 0;
    int impact = 0;
    int end = 0;
    int sound = 0;
    bool hit = false;
    float speed = 1.0f;
    int source = -1;
    int guard = -1;
    std::optional<ViewGuard> cover;
    bool counter = false;
    bool damagePose = true;
    bool attackPose = true;
    int ailment = -1;
    int reviveCell = -1;
    int hitSound = 0x84;
    bool rebirthGuard = false;
    bool barrierBlocked = false;
    bool acidGuard = false;
    int acidWear = 0;
    bool equipBreakPrimary = false;
    int equipBreak = 0;
    bool oathGuard = false; // 真实誓约代挡：原地亮盾，不播放普通护卫的抢位。
};

struct ViewEffect {
    int graphic = 0;
    int unit = -1;
    int cell = -1;
    int start = 0;
    int duration = 0;
    int flightTime = 0;
    ViewPoint flightOffset;
    bool middle = false;
    ViewPoint offset {};
    int growTime = 0;
    int shrinkTime = 0;
    bool loop = false;
    bool floating = false;
    std::uint8_t opacity = 255;
    float flightArc = 0.0f;
    int direction = 0;
    int pose = 0;
    int soraTrack = -1;
    int soraRecipient = -1;
    double soraDirection = 0.0;
    bool soraFallback = false;
    std::optional<ViewPoint> fixedAnchor;
    float soraScale = 1.0f;
    int soraSampleOffset = 0;
    int soraSampleDuration = 0;
};

struct ViewSound {
    int id;
    int cell;
    int at;
    int soraSound = -1;
};

struct ViewScalePoint {
    int at;
    float scale;
};

struct ViewSeal {
    int unit = -1;
    int reactionAt = 0;
    int reactionPose = 0;
    int reactionLength = 0;
    int reactionCount = 0;
    std::vector<ViewScalePoint> pulse;
};

struct ViewPetChange {
    int oldCell = -1;
    int newCell = -1;
    int changeAt = 0;
};

struct ViewBouncePoint {
    ViewPoint position;
    int time = 0;
};

struct ViewBounceFlight {
    int source = -1;
    ViewPoint start;
    std::array<ViewBouncePoint, 4> points {};
    float zoom = 1.0f;
    bool started = false;
    int windGraphic = 0;
};

struct ViewDefeat {
    int unit;
    int direction;
    int hitAt;
    int downAt;
    int fadeAt;
    bool hasDown;
    bool remove;
    std::optional<ViewBounceFlight> bounce{};
};

struct ViewAssassin {
    ViewPoint rear;
    ViewPoint through;
    int direction = 0;
    int appear = 0;
    int rush = 0;
    bool flashBack = false;
};

struct ViewLinkedStrike {
    int primary = -1;
    int start = 0;
    int impact = 0;
    ViewPoint recoil;
};

struct ViewUltimateRush {
    ViewPoint offset;
    int start = 0;
    int reach = 0;
    int finish = 0;
};

struct ViewSteal {
    ViewPoint offset;
    int start = 0;
    int reach = 0;
    int finish = 0;
    int reactionAt = -1;
};

struct ViewSacrificeLeg {
    ViewPoint from;
    ViewPoint to;
    int start = 0;
    int arrive = 0;
};

struct ViewSelfDestruct {
    ViewPoint offset;
    int unit = -1;
    int cell = -1;
    int runAt = 0;
    int spinAt = 0;
    bool departed = false;
};

struct ViewAppearance {
    int unit;
    int graphic;
    int start;
    bool down;
};

struct ViewPlayback {
    Snapshot after;
    std::shared_ptr<sora::NativePlayback> soraPlayback;
    std::shared_ptr<craft::Playback> craftTrack;
    std::shared_ptr<sora::NativeInput> soraInput;
    std::vector<int> path;
    std::vector<ViewContact> contacts;
    std::vector<ViewEffect> effects;
    std::vector<ViewSound> sounds;
    std::optional<ViewSeal> seal;
    std::optional<ViewPetChange> pet;
    std::optional<ViewAssassin> assassin;
    std::optional<ViewLinkedStrike> linkedStrike;
    std::optional<ViewUltimateRush> ultimateRush;
    std::optional<ViewSteal> steal;
    std::optional<ViewSelfDestruct> selfDestruct;
    std::vector<ViewSacrificeLeg> sacrificeRoute;
    int sacrificeExitCell = -1;
    int sacrificeUnit = -1;
    int danceStepUntil = 0;
    std::vector<ViewDefeat> defeats;
    std::vector<ViewAppearance> appearances;
    std::vector<int> hitCells;
    int startCell = -1;
    int endCell = -1;
    int targetCell = -1;
    int direction = 0;
    int pose = 0;
    int poseOffset = 0;
    int travel = 0;
    int exitStart = -1; // 击后移动从伤害、反击与击退展示完毕后开始。
    int impact = 0;
    std::optional<bool> inspectionResult;
    int recoveryAt = -1;
    int statusRecoveryAt = -1;
    int turnCpRecoveryAt = -1;
    int acidWaterUntil = -1;
    int duration = 0;
    int cameraLead = -1;
    int escapeDownEnd = 0;
    int elapsed = 0;
    int previous = -1;
    float clock = 0.0f;
    float rate = 0.80f;
    float focusClock = 0.0f;
    bool focusReady = false;
    bool accelerated = false;
    int finalResultBoundary = -1;
    std::uint64_t finalResultSeenAt = 0;
    std::array<std::uint64_t, kBattleSlots> resultSeenAt {};
    std::array<int, kBattleSlots> resultBoundary {};
    std::array<int, kBattleSlots> leafBreakAt {}; // 0 未触发，否则为本次挡伤时刻 + 1。
    bool simultaneous = false;
    bool appearanceOnly = false;
    bool focusContacts = false;
};

// 只保留演出和镜头状态，任何输入资格仍由 BattleSession::latest 判定。
struct StonePoses;

struct ViewState {
    enum class Stage { CoverMap, RevealBoard, Playing, CoverBoard, RevealMap };
    Stage stage = Stage::CoverMap;
    Snapshot visual;
    std::optional<ViewPlayback> playback;
    std::shared_ptr<craft::Playback> rehearsal; // 预演不持有或改写战斗快照。
    std::optional<ElementField> displayedField;
    std::optional<std::uint64_t> fieldCastRevision;
    std::uint64_t fieldStartedMs = 0;
    std::uint64_t atAwardStartedMs = 0;
    std::optional<Ground> ground;
    TerrainSample terrain;
    std::bitset<kBoardCells> targetRange;
    std::array<int, kBattleSlots> directions {};
    std::array<std::uint64_t, kBattleSlots> castStarts {};
    std::shared_ptr<StonePoses> stonePoses; // 只持有本场战斗的姿势和灰度纹理。
    std::uint64_t tick = 0;
    std::uint64_t stageStart = 0;
    std::uint64_t nextTerrainRead = 0;
    int terrainReport = -1;
    bool bossTerrain = false;
    int sceneryScene = 0; // 只按既有地图身份与完整障碍模板匹配，不扩展快照协议。
    std::uint64_t turnSequence = 0;
    ViewPoint camera, cameraGoal, edgeDirection;
    ViewPoint gamepadPan{};
    int gamepadZoomDirection = 0;
    float edgeTime = 0.0f;
    float zoom = 0.0f;
    float zoomGoal = 0.0f;
    float zoomVelocity = 0.0f;
    // 只在本场战斗内保留玩家滚轮选定的绝对倍率；manual 仅表示手动平移。
    std::optional<float> lockedZoom;
    float commandReferenceZoom = 1.0f; // 当前行动者自动构图时的正常视距。
    std::optional<ViewPoint> wheelAnchor; // 本次平滑缩放时固定的屏幕位置。
    float framingScale = 1.0f;
    int cameraStage = -2;
    int cameraStageStarted = 0;
    int viewportWidth = 0;
    int viewportHeight = 0;
    int mapMusic = -1;
    int mapFloor = 0;
    bool manual = false;
    bool cameraResetPending = false;
    bool openingFocus = true;
    bool targeting = false;
    bool wideTargeting = false;
    bool cameraTogether = false;
    std::optional<ViewPoint> selectionCamera;
    float selectionZoom = 0.0f;
    bool selectionManual = false;
    std::uint64_t selectionSequence = 0;
};

// 原地图缓存只读采样。缺失分块由战场的默认地板接替。
void ReadTacticalTerrain(session::ClientSession& session, const Ground& ground, TerrainSample& sample);
bool DrawTacticalBattle(session::ClientSession& session);
void DrawTacticalPortrait(session::ClientSession& session, const Unit& unit, int left, int top, int width, int height,
    bool faceCamera, std::uint8_t layer);
void DrawTacticalReturnOverlay(session::ClientSession& session);
void DrawWorldRecoveryVisual(session::ClientSession& session);
// 当前可操作单位的实际屏幕脚底，供浮动指令窗与相机共用投影。
bool CommandScreenAnchor(session::ClientSession& session, int& x, int& y);
bool ResetTacticalCamera(session::ClientSession& session);
void SubmitGamepadCameraInput(session::ClientSession& session, ViewPoint pan, int zoomDirection) noexcept;
bool ConsumeTacticalCameraCharacter(session::ClientSession& session, wchar_t character);

} // namespace cg::tactical
