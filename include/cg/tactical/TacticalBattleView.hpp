#pragma once

#include "cg/tactical/TacticalBattle.hpp"

#include <array>

namespace cg::tactical {

struct ViewPoint {
    float x = 0.0f, y = 0.0f;
};

struct TerrainSample {
    static constexpr int first = -32;
    static constexpr int size = kBoardWidth - 2 * first;
    std::array<std::uint16_t, size * size> tiles {};
    std::array<std::uint16_t, size * size> objects {};
    std::array<std::uint16_t, size * size> attributes {};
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
};

struct ViewPlayback {
    Snapshot after;
    std::vector<int> path;
    std::vector<ViewContact> contacts;
    std::vector<ViewEffect> effects;
    std::vector<int> hitCells;
    int startCell = -1;
    int endCell = -1;
    int targetCell = -1;
    int direction = 0;
    int pose = 0;
    int poseOffset = 0;
    int travel = 0;
    int impact = 0;
    int duration = 0;
    int cameraLead = 0;
    int elapsed = 0;
    int previous = -1;
    float clock = 0.0f;
    float rate = 0.80f;
};

// 只保留演出和镜头状态，任何输入资格仍由 BattleSession::latest 判定。
struct ViewState {
    enum class Stage { CoverMap, RevealBoard, Playing, CoverBoard, RevealMap };
    Stage stage = Stage::CoverMap;
    Snapshot visual;
    std::optional<ViewPlayback> playback;
    std::optional<Ground> ground;
    TerrainSample terrain;
    std::bitset<kBoardCells> targetRange;
    std::array<int, kBattleSlots> directions {};
    std::array<std::uint64_t, kBattleSlots> castStarts {};
    std::uint64_t tick = 0;
    std::uint64_t stageStart = 0;
    std::uint64_t nextTerrainRead = 0;
    std::uint64_t turnSequence = 0;
    ViewPoint camera, cameraGoal, edgeDirection;
    float edgeTime = 0.0f;
    float zoom = 0.0f;
    float zoomGoal = 0.0f;
    float wheelZoom = 1.0f;
    int viewportWidth = 0;
    int viewportHeight = 0;
    int mapMusic = -1;
    int mapFloor = 0;
    bool manual = false;
    bool targeting = false;
    bool hitFramed = false;
};

// 原地图缓存只读采样。缺失分块由战场的默认地板接替。
void ReadTacticalTerrain(session::ClientSession& session, const Ground& ground, TerrainSample& sample);
bool DrawTacticalBattle(session::ClientSession& session);
void DrawTacticalReturnOverlay(session::ClientSession& session);
bool ConsumeTacticalCameraCharacter(session::ClientSession& session, wchar_t character);

} // namespace cg::tactical
