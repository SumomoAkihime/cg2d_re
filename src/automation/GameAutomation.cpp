#include "cg/automation/GameAutomation.hpp"

#include "cg/automation/AutomationJson.hpp"
#include "cg/automation/FrameCapture.hpp"
#include "cg/platform/LegacyModuleDigest.hpp"
#include "cg/platform/LegacyWindow.hpp"
#include "cg/platform/Startup.hpp"
#include "cg/scene/character_select/CharacterSelectScene.hpp"
#include "cg/scene/character_select/CharacterAppearance.hpp"
#include "cg/scene/login/LoginInput.hpp"
#include "cg/scene/login/LoginRequest.hpp"
#include "cg/scene/login/LoginScene.hpp"
#include "cg/scene/login/LoginState.hpp"
#include "cg/session/ClientHost.hpp"
#include "cg/session/ClientSession.hpp"
#include "cg/tactical/PetTraits.hpp"
#include "cg/tactical/ArcaneEquipment.hpp"
#include "cg/tactical/TacticalBattleControls.hpp"
#include "cg/tactical/TacticalBattleView.hpp"
#include "cg/text/Encoding.hpp"
#include "cg/ui/WindowRuntime.hpp"
#include "cg/world/SceneState.hpp"

#include "../scene/character_select/CharacterSelectSceneState.hpp"
#include "../ui/WindowExtension.hpp"
#include "../world/WorldMapState.hpp"
#include "../world/PlayerState.hpp"
#include "../script/LuaUI.hpp"
#include "../Yobi/base.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <initializer_list>
#include <limits>
#include <numeric>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include <Windows.h>

namespace cg::automation {
namespace {

using YAML::Node;
using namespace json;

struct InvalidArgument {};

Node Success(const char* status = "observed")
{
    auto result = Object();
    result["ok"] = Boolean(true);
    result["status"] = String(status);
    return result;
}

Node Failure(const char* code, const char* message)
{
    auto result = Object();
    result["ok"] = Boolean(false);
    auto error = Object();
    error["code"] = String(code);
    error["message"] = String(message);
    result["error"] = error;
    return result;
}

void Keys(const Node& arguments, std::initializer_list<std::string_view> allowed)
{
    if (!arguments.IsMap()) throw InvalidArgument{};
    for (const auto& entry : arguments) {
        if (!entry.first.IsScalar() || std::ranges::find(allowed, std::string_view(entry.first.Scalar())) == allowed.end()) {
            throw InvalidArgument{};
        }
    }
}

template<class T>
T Decimal(const Node& argument, const char* tag, T low, T high)
{
    if (!argument || !argument.IsScalar() || argument.Tag() != tag) throw InvalidArgument{};
    const auto& value = argument.Scalar();
    T result{};
    const auto conversion = std::from_chars(value.data(), value.data() + value.size(), result);
    if (conversion.ec != std::errc{} || conversion.ptr != value.data() + value.size()
        || result < low || result > high) throw InvalidArgument{};
    return result;
}

int Int(const Node& argument, int low = (std::numeric_limits<int>::min)(),
    int high = (std::numeric_limits<int>::max)())
{
    return Decimal(argument, IntegerTag, low, high);
}

int OptionalInt(const Node& argument, int fallback, int low, int high)
{
    return argument ? Int(argument, low, high) : fallback;
}

std::uint64_t Identity(const Node& argument)
{
    return Decimal(argument, StringTag, std::uint64_t{0}, (std::numeric_limits<std::uint64_t>::max)());
}

Node Identity(std::uint64_t value)
{
    return String(std::to_string(value));
}

bool OptionalBool(const Node& argument)
{
    if (!argument) return false;
    if (!argument.IsScalar() || argument.Tag() != BooleanTag) throw InvalidArgument{};
    if (argument.Scalar() == "true") return true;
    if (argument.Scalar() == "false") return false;
    throw InvalidArgument{};
}

std::string_view Text(const Node& argument)
{
    if (!argument || !argument.IsScalar() || argument.Tag() != StringTag) throw InvalidArgument{};
    return argument.Scalar();
}

std::wstring LegacyInput(const Node& argument, std::size_t maxBytes)
{
    const auto value = Text(argument);
    if (value.empty() || value.size() > maxBytes * 4 || std::ranges::any_of(value,
        [](unsigned char c) { return c < 0x20 || c == 0x7f; })) throw InvalidArgument{};
    try {
        auto text = cg::text::FromUtf8Wide(value);
        if (text.empty() || cg::text::ToGbk(text).size() > maxBytes) throw InvalidArgument{};
        return text;
    } catch (const std::system_error&) {
        throw InvalidArgument{};
    }
}

Node Wide(std::wstring_view value)
{
    if (value.empty()) return String("");
    const auto length = static_cast<int>(value.size());
    const int bytes = ::WideCharToMultiByte(CP_UTF8, 0, value.data(), length, nullptr, 0, nullptr, nullptr);
    if (bytes <= 0) return Null();
    std::string result(static_cast<std::size_t>(bytes), '\0');
    if (::WideCharToMultiByte(CP_UTF8, 0, value.data(), length, result.data(), bytes, nullptr, nullptr) != bytes) {
        return Null();
    }
    return String(std::move(result));
}

Node Number(float value)
{
    if (!std::isfinite(value)) return Null();
    std::array<char, 32> buffer{};
    const auto converted = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
    if (converted.ec != std::errc{}) return Null();
    return TaggedScalar(std::string(buffer.data(), converted.ptr), FloatTag);
}

int CharacterSlot(const Node& argument)
{
    const auto value = Text(argument);
    if (value == "left") return 0;
    if (value == "right") return 1;
    throw InvalidArgument{};
}

Node SlotName(int slot)
{
    if (slot < 0 || slot > 1) return Null();
    return String(slot == 0 ? "left" : "right");
}

template<std::size_t N>
std::array<std::uint8_t, N> Allocation(const Node& argument, int maximum, int total)
{
    if (!argument || !argument.IsSequence() || argument.size() != N) throw InvalidArgument{};
    std::array<std::uint8_t, N> values{};
    for (std::size_t i = 0; i < N; ++i) values[i] = static_cast<std::uint8_t>(Int(argument[i], 0, maximum));
    if (std::accumulate(values.begin(), values.end(), 0) != total) throw InvalidArgument{};
    return values;
}

bool Connected(session::ClientSession& session)
{
    const auto& connection = session.Connection();
    return connection.Active() && connection.IoEnabled() && !session.Disconnected();
}

bool WorldReady(session::ClientSession& session)
{
    const auto& scene = session.WorldScene();
    return Connected(session) && scene.sceneType == 9 && scene.sceneState == 3
        && scene.pendingSceneType < 0 && scene.worldEntryRepliesPendingMask == 0
        && scene.gameplayRepliesSuppressed == 0 && scene.player && scene.player->action && scene.map.crypt;
}

bool CharacterSelectReady(session::ClientSession& session)
{
    const auto& scene = session.WorldScene();
    return Connected(session) && scene.sceneType == 3 && scene.sceneState == 11
        && scene.pendingSceneType < 0 && session.Connection().LoginRequests().status == 0;
}

const char* SceneName(int type)
{
    switch (type) {
    case 1: return "login";
    case 2: return "server_select";
    case 3: return "character_select";
    case 4: return "character_creation";
    case 5: case 6: return "character_entering";
    case 7: return "logging_out";
    case 9: return "world";
    case 10: return "legacy_battle";
    default: return "other";
    }
}

Node Scene(const world::WorldSceneRuntimeState& scene)
{
    auto result = Object();
    result["name"] = String(SceneName(scene.sceneType));
    result["type"] = Integer(scene.sceneType);
    result["state"] = Integer(scene.sceneState);
    result["pending_type"] = scene.pendingSceneType < 0 ? Null() : Integer(scene.pendingSceneType);
    return result;
}

Node CharacterStatus(session::ClientSession& session)
{
    const auto& scene = session.WorldScene();
    if ((scene.sceneType != 9 && scene.sceneType != 10) || !scene.player || !scene.player->action) return Null();
    auto result = Object();
    const auto& player = *scene.player;
    result["name"] = Wide(player.name);
    result["level"] = Integer(player.level);
    result["experience"] = Integer(player.value58.Peek());
    result["injury"] = Integer(player.valueF4);
    result["gold"] = Integer(player.valueFC);
    result["hp"] = Integer(player.hp.Peek());
    result["max_hp"] = Integer(player.maxHp.Peek());
    result["mp"] = Integer(player.fp.Peek());
    result["max_mp"] = Integer(player.maxFp.Peek());
    result["facing"] = Integer(player.action->direction);
    result["job"] = Wide(scene.playerSkills.jobName);
    result["attack"] = Integer(player.values78[8]);
    result["defense"] = Integer(player.values78[9]);
    result["agility"] = Integer(player.values78[10]);
    return result;
}

Node MapStatus(session::ClientSession& session)
{
    const auto& scene = session.WorldScene();
    if ((scene.sceneType != 9 && scene.sceneType != 10) || !scene.map.crypt || !scene.player
        || !scene.player->action) return Null();
    auto result = Object();
    const auto& map = scene.map;
    const auto& move = scene.movement;
    result["id"] = Unsigned(map.mapId);
    result["floor"] = Integer(map.floor);
    result["name"] = Wide(map.name);
    result["width"] = Unsigned(map.width);
    result["height"] = Unsigned(map.height);
    result["x"] = Integer(map.crypt->playerX.Peek());
    result["y"] = Integer(map.crypt->playerY.Peek());
    result["facing"] = Integer(scene.player->action->direction);
    result["moving"] = Boolean(move.pathRebuildPending != 0 || move.pathCount != 0
        || move.pendingDirectionCount != 0 || map.movementStepXBits != 0 || map.movementStepYBits != 0);
    result["waiting_for_map"] = Boolean(map.waitingForRectangleData != 0 || scene.worldEntryRepliesPendingMask != 0);
    result["transition_pending"] = Boolean(move.transitionRequestPending != 0 || move.directionalTransitionPending != 0);
    auto nearbyNpcs = Array();
    auto visibleNpcs = Array();
    const auto onScreen = [](int dx, int dy) {
        return std::abs(dx+dy)*32+32 < platform::gWindowWidth/2 &&
            std::abs(dy-dx)*24+48 < platform::gWindowHeight/2;
    };
    if (scene.objects) {
        const int playerX = map.crypt->playerX.Peek();
        const int playerY = map.crypt->playerY.Peek();
        const auto maximum = static_cast<int>(scene.objects->size());
        const int upper = std::clamp(scene.objectUpperBound, 0, maximum);
        for (int index = 0; index < upper; ++index) {
            const auto& object = (*scene.objects)[static_cast<std::size_t>(index)];
            if (object.used == 0 || (object.category & 7u) == 0 || !object.action) continue;
            const int x = object.action->mapX1E0.Peek();
            const int y = object.action->mapY1F0.Peek();
            const auto dx = static_cast<std::int64_t>(x) - playerX;
            const auto dy = static_cast<std::int64_t>(y) - playerY;
            if ((object.category & 1u)==0 || dx < -32 || dx > 32 || dy < -32 || dy > 32 ||
                (dx == 0 && dy == 0) || !onScreen(static_cast<int>(dx),static_cast<int>(dy))) continue;
            const bool adjacent = dx >= -1 && dx <= 1 && dy >= -1 && dy <= 1;
            auto npc = Object();
            npc["id"] = Integer(object.objectIndex);
            npc["name"] = Wide(object.action->displayName.empty() ? object.name54 : object.action->displayName);
            npc["x"] = Integer(x);
            npc["y"] = Integer(y);
            npc["adjacent"] = Boolean(adjacent);
            npc["can_attempt_talk"] = Boolean(adjacent && !move.pathCount && scene.npcDialog.type < 0);
            visibleNpcs.push_back(npc);
            if (adjacent) nearbyNpcs.push_back(npc);
        }
    }
    result["nearby_npcs"] = nearbyNpcs;
    result["visible_npcs"] = visibleNpcs;
    auto landmarks = Array();
    auto destinations = Array();
    const int px = map.crypt->playerX.Peek(), py = map.crypt->playerY.Peek();
    if (!map.waitingForRectangleData && !map.movementStepXBits && !map.movementStepYBits &&
        map.spanX > 0 && map.spanY > 0 && map.spanX * map.spanY <= static_cast<int>(map.data.hits.size())) {
        for (int j=0;j<map.spanY;++j) for (int i=0;i<map.spanX;++i) {
            const int x = map.xStart+i, y = map.yStart+j, dx=x-px, dy=y-py;
            if (x<0 || y<0 || x>=static_cast<int>(map.width) || y>=static_cast<int>(map.height) || !onScreen(dx,dy)) continue;
            const int n = j*map.spanX+i;
            const int obj=map.data.objects[n], hit=map.data.hits[n]&255;
            if (obj>=10334 && obj<=10337) {
                static constexpr int axes[][2]={{1,0},{0,-1},{-1,0},{0,1}};
                static constexpr const char* names[]={"up_right","up_left","down_left","down_right"};
                const int k=obj-10334;
                auto arrow=Object();
                arrow["kind"]=String("arrow"); arrow["x"]=Integer(x); arrow["y"]=Integer(y);
                arrow["dx"]=Integer(axes[k][0]); arrow["dy"]=Integer(axes[k][1]);
                arrow["screen"]=String(names[k]);landmarks.push_back(arrow);
            } else if (hit==10 && (obj>2 || map.data.tiles[n])) {
                auto exit=Object();
                exit["kind"]=String(obj==12002 ? "stairs" : "visible_transition");
                exit["source"]=String(obj>2 ? "object" : "map_tile");
                exit["x"]=Integer(x);exit["y"]=Integer(y);landmarks.push_back(exit);
            }
            if (std::max(std::abs(dx),std::abs(dy))>=2 && hit!=10 && (map.data.tiles[n] || obj>2)
                && map.data.walkability[n]!=1) {
                auto cell=Array();cell.push_back(Integer(x));cell.push_back(Integer(y));destinations.push_back(cell);
            }
        }
    }
    result["landmarks"]=landmarks;
    result["short_destinations"]=destinations;
    result["route_limit"]=Integer(32);
    result["buffer_width"]=Integer(map.spanX);result["buffer_height"]=Integer(map.spanY);
    result["copilot"]=Boolean(script::getAutoCopliotState(session)!=0);
    result["walk_status"]=String(script::ShortRouteStatus(session,false));
    return result;
}

Node SessionState(session::ClientSession& session)
{
    auto result = Success();
    auto& connection = session.Connection();
    const auto& request = connection.LoginRequests();
    const auto& scene = session.WorldScene();
    result["scene"] = Scene(scene);
    auto network = Object();
    network["active"] = Boolean(connection.Active());
    network["io_enabled"] = Boolean(connection.IoEnabled());
    network["authenticated"] = Boolean(Connected(session) && connection.LoginAccepted());
    network["disconnected"] = Boolean(session.Disconnected());
    network["server_index"] = Integer(request.selectedServerIndex);
    network["phase"] = Integer(request.serverConnectionPhase);
    network["step"] = Integer(request.connectionStep);
    result["connection"] = network;
    result["selected_slot"] = SlotName(request.selectedCharacterIndex);
    result["character_select_ready"] = Boolean(CharacterSelectReady(session));
    result["creation_ready"] = Boolean(scene.sceneType == 4 && scene.sceneState == 3
        && scene.pendingSceneType < 0 && Connected(session) && request.status == 0);
    result["world_ready"] = Boolean(WorldReady(session));
    result["disconnect_notice_ready"] = Boolean(world::DisconnectNoticeReady(session));
    auto worldEntry = Object();
    worldEntry["pending_reply_mask"] = Unsigned(scene.worldEntryRepliesPendingMask);
    worldEntry["suppressed"] = Unsigned(scene.gameplayRepliesSuppressed);
    worldEntry["player_object_index"] = scene.player ? Unsigned(scene.player->objectIndex) : Null();
    worldEntry["player_action"] = Boolean(scene.player && scene.player->action);
    auto worldEntryMap = Object();
    worldEntryMap["waiting_for_rectangle_data"] = Unsigned(scene.map.waitingForRectangleData);
    worldEntryMap["width"] = Unsigned(scene.map.width);
    worldEntryMap["height"] = Unsigned(scene.map.height);
    worldEntryMap["crypt_present"] = Boolean(scene.map.crypt != nullptr);
    worldEntry["map"] = worldEntryMap;
    result["world_entry"] = worldEntry;
    const auto notice = character_select::CharacterEntryNotice(connection);
    result["usage_notice_pending"] = Boolean(!notice.empty());
    result["usage_notice_ready"] = Boolean(character_select::CharacterEntryNoticeReady(connection));
    auto noticeLines = Array();
    for (const auto line : notice) noticeLines.push_back(Wide(line));
    result["usage_notice_lines"] = noticeLines;
    const bool formReady = login::InitialLoginFormReady(connection);
    const bool serverReady = scene.sceneType == 2 && scene.sceneState == 1 && scene.pendingSceneType < 0;
    result["login_form_ready"] = Boolean(formReady);
    result["server_select_ready"] = Boolean(serverReady);
    result["request_state"] = Integer(request.status);
    auto replies = Object();
    replies["character_list"] = Integer(request.characterListReplyCode);
    replies["character_creation"] = Integer(request.characterCreationReplyCode);
    replies["character_login"] = Integer(request.loginReplyCode);
    replies["logout"] = Integer(request.logoutReplyCode);
    result["reply_codes"] = replies;
    auto entryFailure = Object();
    entryFailure["attempt"] = Identity(request.characterLoginAttempt);
    entryFailure["code"] = String(std::string(login::CharacterLoginFailureCode(request.characterLoginFailure)));
    entryFailure["notice_ready"] = Boolean(login::CharacterLoginFailureNoticeReady(connection));
    result["character_login_failure"] = entryFailure;

    auto slots = Array();
    const bool listKnown = Connected(session) && connection.LoginAccepted() && request.characterListReplyCode == 1
        && ((scene.sceneType == 3 && scene.sceneState >= 9) || scene.sceneType == 4
            || scene.sceneType == 5 || scene.sceneType == 6 || scene.sceneType == 7
            || scene.sceneType == 9 || scene.sceneType == 10);
    for (std::size_t i = 0; i < request.characters.size(); ++i) {
        const auto& character = request.characters[i];
        auto slot = Object();
        slot["slot"] = SlotName(static_cast<int>(i));
        slot["known"] = Boolean(listKnown);
        slot["occupied"] = listKnown ? Boolean(!character.name.empty()) : Null();
        if (listKnown && !character.name.empty()) {
            slot["name"] = Wide(character.name);
            slot["level"] = Integer(character.value12);
            slot["job"] = Wide(character.jobText);
            slot["graphic"] = Integer(character.graphicNo);
        }
        slots.push_back(slot);
    }
    result["characters"] = slots;
    if (scene.sceneType == 1 || scene.sceneType == 2) {
        auto servers = Array();
        for (std::size_t i = 0; i < login::gLoginServerRecords_D69798.size(); ++i) {
            const auto& server = login::gLoginServerRecords_D69798[i];
            if (!server.available) continue;
            auto entry = Object();
            entry["server_index"] = Unsigned(i);
            entry["label"] = Wide(server.address);
            servers.push_back(entry);
        }
        result["servers"] = servers;
    }
    result["character"] = CharacterStatus(session);
    result["map"] = MapStatus(session);
    result["tactical_active"] = Boolean(session.Tactical().Active());
    return result;
}

Node Login(session::ClientSession& session, const Node& arguments)
{
    Keys(arguments, {"server_index", "account", "password"});
    const auto server = arguments["server_index"];
    const int index = server ? Int(server, 0, static_cast<int>(login::gLoginServerRecords_D69798.size()) - 1) : -1;
    if (index >= 0 && !login::gLoginServerRecords_D69798[static_cast<std::size_t>(index)].available) {
        return Failure("SERVER_UNAVAILABLE", "指定的服务器索引未配置为可用。");
    }
    auto account = LegacyInput(arguments["account"], login::LoginInputValueCapacity - 1);
    auto password = LegacyInput(arguments["password"], login::LoginInputValueCapacity - 1);
    auto& connection = session.Connection();
    const auto& scene = session.WorldScene();
    if (scene.sceneType == 1) {
        if (!login::InitialLoginFormReady(connection)) {
            return Failure("LOGIN_FORM_NOT_READY", "初始账号页尚未就绪。");
        }
        if (!login::SubmitInitialLoginForm(connection, account, password)) {
            return Failure("LOGIN_FORM_INVALID", "账号或口令不符合当前原登录表单的输入规则。");
        }
        auto result = Success("queued");
        result["next_step"] = String("wait_for_server_select_then_login");
        return result;
    }
    if (scene.sceneType != 2 || scene.sceneState != 1 || scene.pendingSceneType >= 0) {
        return Failure("SCENE_UNAVAILABLE", "当前场景无法开始账号登录。");
    }
    if (index < 0) return Failure("SERVER_INDEX_REQUIRED", "服务器选择页需要指定已配置的服务器索引。");

    platform::ComputeExecutableDigest_5202E0(login::gExecutableDigest);
    auto& request = connection.LoginRequests();
    request.account = std::move(account);
    request.rememberManualLogin = false;
    request.password = std::move(password);
    request.selectedServerIndex = static_cast<std::int16_t>(index);
    request.selectedLoginServerGroup = index / 20;
    request.serverPage = (index % 20) / 10;
    request.serverHighlight = index % 10;
    request.autoLoginPending = false;
    request.autoLoginCharacterSlot = -1;
    world::SetCurrentSceneTypeAndState(session, 2, 2);
    auto result = Success("queued");
    result["next_step"] = String("wait_for_character_select");
    return result;
}

Node PickCharacter(session::ClientSession& session, const Node& arguments, bool create)
{
    Keys(arguments, {"slot"});
    const int slot = CharacterSlot(arguments["slot"]);
    if (!CharacterSelectReady(session)) return Failure("SCENE_UNAVAILABLE", "角色列表尚未进入可选择状态。");
    auto& request = session.Connection().LoginRequests();
    if (request.characters[static_cast<std::size_t>(slot)].name.empty() != create) {
        return create ? Failure("SLOT_OCCUPIED", "该角色栏已有角色。") : Failure("SLOT_EMPTY", "该角色栏为空。");
    }
    if (request.autoLoginPending && request.autoLoginCharacterSlot >= 0) {
        return Failure("REQUEST_PENDING", "已有选角请求等待本帧处理。");
    }
    if (create) {
        if (!character_select::BeginCharacterCreation(session.Connection(), static_cast<std::uint32_t>(slot))) {
            return Failure("SCENE_UNAVAILABLE", "创建界面暂不可进入。");
        }
    } else {
        request.autoLoginCharacterSlot = slot;
        request.autoLoginPending = true;
    }
    auto result = Success(create ? "applied" : "queued");
    result["slot"] = SlotName(slot);
    return result;
}

Node ConfirmEntry(session::ClientSession& session, const Node& arguments)
{
    Keys(arguments, {"slot"});
    const int slot = CharacterSlot(arguments["slot"]);
    if (!Connected(session) || !character_select::ConfirmCharacterEntry(session.Connection(), static_cast<std::uint32_t>(slot))) {
        return Failure("ENTRY_NOTICE_UNAVAILABLE", "当前角色栏没有已显示并可确认的入场提示。");
    }
    auto result = Success("queued");
    result["slot"] = SlotName(slot);
    return result;
}

Node ConfirmEntryFailure(session::ClientSession& session, const Node& arguments)
{
    Keys(arguments, {"attempt"});
    const auto attempt = Identity(arguments["attempt"]);
    auto& connection = session.Connection();
    if (attempt != connection.LoginRequests().characterLoginAttempt) {
        return Failure("STALE_ENTRY_FAILURE", "当前角色入场尝试与待确认的失败提示不一致。");
    }
    if (!login::ConfirmCharacterLoginFailureNotice(connection, attempt)) {
        return Failure("SCENE_UNAVAILABLE", "当前场景没有已显示并可确认的角色入场失败提示。");
    }
    return Success("applied");
}

Node CreationOptions(session::ClientSession& session)
{
    auto result = Success();
    auto& connection = session.Connection();
    const auto& scene = session.WorldScene();
    const bool ready = Connected(session) && scene.sceneType == 4 && scene.sceneState == 3
        && scene.pendingSceneType < 0 && connection.LoginRequests().status == 0;
    result["ready"] = Boolean(ready);
    result["puk_version"] = Integer(connection.PukVersion());

    const auto& draft = connection.CharacterSelectUi().creationDraft;
    auto defaults = Object();
    int defaultFamily = ready ? draft.characterFamily9A57E0 : character_select::DefaultCharacterFamily(connection);
    int defaultCharacter = ready ? draft.characterIndex9A4CFC : 0;
    const auto& catalog = character_select::GetCharacterCatalog();
    if (catalog.configured && !character_select::CharacterAppearanceAvailable(connection, defaultFamily, defaultCharacter)) {
        if (defaultFamily < 0 || defaultFamily > character_select::MaximumCharacterFamily(connection)
            || catalog.FirstOnPage(defaultFamily) < 0) {
            defaultFamily = catalog.FirstPage(connection.PukVersion());
        }
        defaultCharacter = defaultFamily >= 0 ? catalog.FirstOnPage(defaultFamily) : -1;
    }
    defaults["family"] = Integer(defaultFamily);
    defaults["character"] = Integer(defaultCharacter);
    defaults["variant"] = Integer(ready ? draft.variantIndex9A5B00 : 0);
    defaults["style"] = Integer(0);
    defaults["color"] = Integer(0);
    result["appearance_defaults"] = defaults;

    auto families = Array();
    for (int family = 0; family <= character_select::MaximumCharacterFamily(connection); ++family) {
        auto entry = Object();
        entry["family"] = Integer(family);
        auto characters = Array();
        for (int character = 0; character < 14; ++character) {
            if (character_select::CharacterAppearanceAvailable(connection, family, character)) {
                characters.push_back(Integer(character));
            }
        }
        entry["characters"] = characters;
        families.push_back(entry);
    }
    result["families"] = families;
    result["variant_max"] = Integer(3);
    result["style_max"] = Integer(4);
    result["color_max"] = Integer(4);
    result["name_max_gbk_bytes"] = Integer(16);
    auto attributes = Array();
    for (const auto* name : {"体力", "力量", "强度", "速度", "魔法"}) attributes.push_back(String(name));
    auto elements = Array();
    for (const auto* name : {"地", "水", "火", "风"}) elements.push_back(String(name));
    result["attribute_order"] = attributes;
    result["attribute_total"] = Integer(30);
    result["attribute_max"] = Integer(15);
    result["element_order"] = elements;
    result["element_total"] = Integer(10);
    auto opposites = Array();
    for (int index = 0; index < 2; ++index) {
        auto pair = Array();
        pair.push_back(Integer(index));
        pair.push_back(Integer(index + 2));
        opposites.push_back(pair);
    }
    result["element_exclusive_pairs"] = opposites;
    return result;
}

Node CreateCharacter(session::ClientSession& session, const Node& arguments)
{
    Keys(arguments, {"slot", "name", "attributes", "elements", "appearance"});
    const int slot = CharacterSlot(arguments["slot"]);
    const auto name = LegacyInput(arguments["name"], 16);
    const auto attributes = Allocation<5>(arguments["attributes"], 15, 30);
    const auto elements = Allocation<4>(arguments["elements"], 10, 10);
    if ((elements[0] != 0 && elements[2] != 0) || (elements[1] != 0 && elements[3] != 0)) {
        return Failure("INVALID_ALLOCATION", "互斥的元素不能同时分配点数。");
    }
    const auto& scene = session.WorldScene();
    if (!Connected(session) || scene.sceneType != 4 || scene.sceneState != 3 || scene.pendingSceneType >= 0) {
        return Failure("SCENE_UNAVAILABLE", "角色创建外观页尚未就绪。");
    }
    auto& connection = session.Connection();
    const auto& draft = connection.CharacterSelectUi().creationDraft;
    character_select::CharacterCreationForm form{name, attributes, elements, draft.characterFamily9A57E0,
        draft.characterIndex9A4CFC, draft.variantIndex9A5B00, 0, 0};
    if (const auto appearance = arguments["appearance"]) {
        Keys(appearance, {"family", "character", "variant", "style", "color"});
        form.family = OptionalInt(appearance["family"], form.family, 0, 2);
        form.character = OptionalInt(appearance["character"], form.character, 0, 13);
        form.variant = OptionalInt(appearance["variant"], form.variant, 0, 3);
        form.style = OptionalInt(appearance["style"], form.style, 0, 4);
        form.color = OptionalInt(appearance["color"], form.color, 0, 4);
    }
    using character_select::CreationFormResult;
    switch (character_select::ConfirmCharacterCreation(connection, static_cast<std::uint32_t>(slot), form)) {
    case CreationFormResult::Queued: {
        auto result = Success("queued");
        result["slot"] = SlotName(slot);
        return result;
    }
    case CreationFormResult::DuplicateName: return Failure("DUPLICATE_NAME", "现有角色使用了相同名字。");
    case CreationFormResult::InvalidName: return Failure("INVALID_NAME", "角色名不符合原创建表单规则。");
    case CreationFormResult::InvalidAppearance: return Failure("INVALID_APPEARANCE", "当前客户端版本不允许所选形象。");
    default: return Failure("SCENE_UNAVAILABLE", "提交时的角色栏与当前创建页不匹配。");
    }
}

Node FieldResult(world::detail::FieldRequestResult result)
{
    using world::detail::FieldRequestResult;
    switch (result) {
    case FieldRequestResult::Queued: return Success("queued");
    case FieldRequestResult::Applied: return Success("applied");
    case FieldRequestResult::Blocked: return Failure("BLOCKED_CELL", "目的地必须为可通行的相邻地图格。");
    case FieldRequestResult::Throttled: return Failure("THROTTLED", "当前动作处于原客户端节流间隔。");
    case FieldRequestResult::NoNpc: return Failure("NPC_NOT_FOUND", "指定方向的相邻格没有可交互 NPC。");
    case FieldRequestResult::QueueFull: return Failure("SEND_QUEUE_FULL", "客户端发送队列暂无空间。");
    default: return Failure("FIELD_UNAVAILABLE", "当前地图状态尚不能移动或交互。");
    }
}

bool MatchesFieldOrigin(session::ClientSession& session, const Node& arguments)
{
    const int floor = Int(arguments["expected_floor"]);
    const int fromX = Int(arguments["expected_x"], 0, INT16_MAX);
    const int fromY = Int(arguments["expected_y"], 0, INT16_MAX);
    const auto& map = session.WorldScene().map;
    return WorldReady(session) && map.crypt && map.floor == floor
        && map.crypt->playerX.Peek() == fromX && map.crypt->playerY.Peek() == fromY;
}

Node Move(session::ClientSession& session, const Node& arguments)
{
    Keys(arguments, {"x", "y", "expected_floor", "expected_x", "expected_y"});
    const int x = Int(arguments["x"], 0, INT16_MAX);
    const int y = Int(arguments["y"], 0, INT16_MAX);
    if ((arguments["expected_floor"] || arguments["expected_x"] || arguments["expected_y"])
        && !MatchesFieldOrigin(session, arguments)) {
        return Failure("STALE_POSITION", "地图或出发位置已变化，请重新观察。");
    }
    return FieldResult(world::detail::QueueFieldStep(session, x, y));
}

Node Turn(session::ClientSession& session, const Node& arguments)
{
    Keys(arguments, {"direction", "interact", "expected_floor", "expected_x", "expected_y", "expected_target"});
    const int direction = Int(arguments["direction"], 0, 7);
    const bool interact = OptionalBool(arguments["interact"]);
    int target = -1;
    if (arguments["expected_floor"] || arguments["expected_x"] || arguments["expected_y"] || arguments["expected_target"]) {
        if (!interact) throw InvalidArgument{};
        target = Int(arguments["expected_target"], 0);
        if (!MatchesFieldOrigin(session, arguments))
            return Failure("STALE_POSITION", "地图或交互位置已变化，请重新观察。");
    }
    return FieldResult(world::detail::RequestFieldTurn(session, direction, interact, target));
}

bool VisibleWindow(const ui::WindowInstance* window, session::ClientSession& session)
{
    std::int32_t left, top, right, bottom;
    return window && ui::WindowRuntime_HudWindowRect(session, *window, left, top, right, bottom);
}

ui::WindowInstance* LiveDialog(session::ClientSession& session)
{
    const auto& npc = session.WorldScene().npcDialog;
    const auto& dialog = session.UiFrame().native.dialog;
    if (npc.type < 0 || dialog.reply.request != npc.request
        || dialog.reply.target != npc.target || dialog.reply.type != npc.type) {
        return nullptr;
    }
    // 原普通对话以 37 打开，36 与 37 共用对话数据和动态窗口原型。
    auto* window = ui::WindowRuntime_FindInstance(session, ui::WindowId_DialogCreate);
    auto* shared = ui::WindowRuntime_FindInstance(session, ui::WindowId_Dialog);
    const bool live = VisibleWindow(window, session) && window->generation != 0;
    const bool sharedLive = VisibleWindow(shared, session) && shared->generation != 0;
    if (live && sharedLive && window != shared) return nullptr;
    if (live) return window;
    return sharedLive ? shared : nullptr;
}

bool ReplySupported(session::ClientSession& session)
{
    const auto& message = session.UiFrame().native.dialog.message;
    const auto& scene = session.WorldScene();
    const int type = scene.npcDialog.type;
    return (type == 0 || type == 2 || type == 10) && message.inputCount == 0 && message.reply
        && WorldReady(session) && !session.Tactical().Active() && scene.logoutToTownPending == 0;
}

Node Dialogue(session::ClientSession& session)
{
    auto result = Success();
    const auto& npc = session.WorldScene().npcDialog;
    result["active"] = Boolean(npc.type >= 0);
    result["reply_supported"] = Boolean(false);
    if (npc.type < 0) return result;

    result["type"] = Integer(npc.type);
    result["request"] = Integer(npc.request);
    result["target"] = Integer(npc.target);
    result["value"] = Integer(npc.value);
    const auto* window = LiveDialog(session);
    if (!window) {
        const bool ordinary = npc.type == 0 || npc.type == 1 || npc.type == 2 ||
            npc.type == 10 || npc.type == 11 || npc.type == 35;
        result["kind"] = String(ordinary ? "ordinary_pending" : "specialized");
        return result;
    }

    const auto& message = session.UiFrame().native.dialog.message;
    result["kind"] = String(message.inputCount == 0 ? "ordinary" : "ordinary_text_input");
    result["generation"] = Unsigned(window->generation);
    result["reply_supported"] = Boolean(ReplySupported(session));
    auto lines = Array();
    auto options = Array();
    if (message.lines) {
        for (int i = 0; i < message.lineCount; ++i) {
            const auto& line = message.lines[i].text;
            lines.push_back(Wide(line));
            if (message.inputCount == 0 && message.firstSelectableLine > 0
                && i >= message.firstSelectableLine && !line.empty()) {
                auto option = Object();
                option["row"] = Integer(i - message.firstSelectableLine);
                option["text"] = Wide(line);
                options.push_back(option);
            }
        }
    }
    auto buttons = Array();
    for (int bit = 1; bit <= 32; bit <<= 1) {
        if ((message.buttons & bit) != 0) buttons.push_back(Integer(bit));
    }
    result["buttons"] = buttons;
    result["lines"] = lines;
    result["options"] = options;
    return result;
}

Node ReplyDialogue(session::ClientSession& session, const Node& arguments)
{
    Keys(arguments, {"generation", "request", "target", "button", "row",
        "expected_hp", "expected_mp", "expected_gold"});
    const auto generation = Decimal(arguments["generation"], IntegerTag, std::uint32_t{1}, UINT32_MAX);
    const int request = Int(arguments["request"]);
    const int target = Int(arguments["target"]);
    const auto buttonArg = arguments["button"];
    const auto rowArg = arguments["row"];
    if (static_cast<bool>(buttonArg) == static_cast<bool>(rowArg)) throw InvalidArgument{};
    const int button = buttonArg ? Int(buttonArg, 1, 32) : 0;
    const int row = rowArg ? Int(rowArg, 0) : -1;
    if (button != 0 && (button & (button - 1)) != 0) throw InvalidArgument{};

    const auto* window = LiveDialog(session);
    const auto& npc = session.WorldScene().npcDialog;
    if (!window) {
        if (npc.type >= 0 && npc.type != 0 && npc.type != 2 && npc.type != 10) {
            return Failure("DIALOGUE_UNSUPPORTED", "当前 NPC 窗口没有可直接提交的普通答复。");
        }
        return Failure("STALE_DIALOGUE", "当前没有对应的普通对话窗口。");
    }
    if (window->generation != generation || npc.request != request || npc.target != target) {
        return Failure("STALE_DIALOGUE", "当前对话身份与请求不一致。");
    }
    if (!ReplySupported(session)) return Failure("DIALOGUE_UNSUPPORTED", "当前 NPC 窗口暂不支持此答复。");

    auto& message = session.UiFrame().native.dialog.message;
    if (button != 0 && (message.buttons & button) == 0) {
        return Failure("OPTION_UNAVAILABLE", "该按钮不在当前对话中。");
    }
    if (row >= 0 && (!message.lines || message.firstSelectableLine <= 0
        || row >= message.lineCount - message.firstSelectableLine
        || message.lines[message.firstSelectableLine + row].text.empty())) {
        return Failure("OPTION_UNAVAILABLE", "该行不是当前对话的选择项。");
    }
    // 只比较本次报价依赖的字段，其他资源自然回复不影响无关服务。
    const auto& player = *session.WorldScene().player;
    if ((arguments["expected_hp"] && Int(arguments["expected_hp"], 0) != player.hp.Peek())
        || (arguments["expected_mp"] && Int(arguments["expected_mp"], 0) != player.fp.Peek())
        || (arguments["expected_gold"] && Int(arguments["expected_gold"], 0) != player.valueFC)) {
        return Failure("STALE_RESOURCES", "人物资源已变化，请重新核对当前对话。");
    }
    const auto windowId = window->id;
    if (message.reply(session, button, row, message.inputTexts.data(), 0) == 0) {
        return Failure("DIALOGUE_REJECTED", "原对话流程未接受发送请求。");
    }
    auto result = Success("queued");
    if (auto* current = ui::WindowRuntime_FindInstance(session, windowId);
        current == window && current->generation == generation) {
        current->state |= 0x8000u;
        message.closeCallbackPending = 0;
        // 原生回调在 SendDialogResponse 入队后清空 npc.type。仅记录原页，不能证明服务器领奖。
        if (npc.type >= 0) return result;
        auto close = Object();
        close["generation"] = Unsigned(generation);
        close["request"] = Integer(request);
        close["target"] = Integer(target);
        close["button"] = Integer(button);
        result["close_requested"] = close;
    }
    return result;
}

Node Inventory(session::ClientSession& session)
{
    auto result = Success();
    const auto& scene = session.WorldScene();
    const bool available = (scene.sceneType == 9 || scene.sceneType == 10) && scene.player && scene.player->action;
    result["available"] = Boolean(available);
    auto items = Array();
    auto pets = Array();
    auto skills = Array();
    if (available) {
        const auto& bag = session.UiFrame().native.business;
        result["bag_page"] = Integer(bag.bagCurrentPage);
        result["bag_pages"] = Integer(bag.bagPageCount);
        for (std::size_t i = 0; i < scene.playerItems.size(); ++i) {
            const auto& item = scene.playerItems[i];
            if (item.used == 0) continue;
            auto entry = Object();
            entry["slot"] = Unsigned(i);
            entry["equipment"] = Boolean(i < 8);
            entry["name"] = Wide(item.name);
            entry["id"] = Integer(item.itemId);
            entry["count"] = Integer(item.count);
            entry["type"] = Integer(item.itemType);
            entry["version"] = Identity(item.observationVersion);
            entry["quantity"] = Integer(std::max(1,item.count));
            if (item.itemType>=0 && item.itemType<=6) {
                entry["equip_slot"] = Integer(2);
                entry["job_requirement"] = String("server_check");
            }
            entry["level"] = Integer(item.level);
            entry["image"] = Integer(item.imageNo);
            items.push_back(entry);
        }

        if (scene.petRecords) {
            for (std::size_t i = 0; i < scene.petRecords->size(); ++i) {
                const auto& pet = (*scene.petRecords)[i];
                if (pet.used == 0) continue;
                auto entry = Object();
                entry["slot"] = Unsigned(i);
                entry["name"] = Wide(pet.name6BD.empty() ? pet.name6AC : pet.name6BD);
                entry["species_name"] = Wide(pet.name6AC);
                entry["level"] = Integer(pet.value08);
                entry["experience"] = Integer(pet.values0C[4].Peek());
                entry["next_experience"] = Integer(pet.values0C[5].Peek());
                entry["hp"] = Integer(pet.values0C[0].Peek());
                entry["max_hp"] = Integer(pet.values0C[1].Peek());
                entry["mp"] = Integer(pet.values0C[2].Peek());
                entry["max_mp"] = Integer(pet.values0C[3].Peek());
                entry["status"] = Integer(pet.flags6AA);
                entry["following"] = Boolean(pet.follow6D4 != 0);
                auto techniques = Array();
                for (std::size_t s = 0; s < pet.techniquesD8.size(); ++s) {
                    const auto& petSkill = pet.techniquesD8[s];
                    if (petSkill.used == 0) continue;
                    auto technique = Object();
                    technique["slot"] = Unsigned(s);
                    technique["tech"] = Integer(petSkill.techniqueId);
                    technique["name"] = Wide(petSkill.name);
                    technique["description"] = Wide(petSkill.description);
                    technique["mp"] = Integer(petSkill.fp);
                    techniques.push_back(technique);
                }
                entry["techniques"] = techniques;
                pets.push_back(entry);
            }
        }

        for (std::size_t i = 0; i < scene.playerSkills.skills.size(); ++i) {
            const auto& skill = scene.playerSkills.skills[i];
            if (skill.name.empty()) continue;
            auto entry = Object();
            entry["slot"] = Unsigned(i);
            entry["id"] = Integer(skill.skillId);
            entry["name"] = Wide(skill.name);
            entry["level"] = Integer(skill.level);
            entry["max_level"] = Integer(skill.maxLevel);
            entry["experience"] = Integer(skill.experience);
            entry["next_experience"] = Integer(skill.nextExperience);
            auto techniques = Array();
            for (std::size_t s = 0; s < skill.techniques3C.size(); ++s) {
                const auto& child = skill.techniques3C[s];
                if (child.used88 == 0 || child.name.empty()) continue;
                auto technique = Object();
                technique["sub_slot"] = Unsigned(s);
                technique["name"] = Wide(child.name);
                technique["description"] = Wide(child.description);
                techniques.push_back(technique);
            }
            entry["techniques"] = techniques;
            skills.push_back(entry);
        }
    }
    result["items"] = items;
    result["pets"] = pets;
    result["skills"] = skills;
    return result;
}

using tactical::Kind;

constexpr std::array kActionKinds{
    std::pair{Kind::Move, "move"}, std::pair{Kind::Attack, "attack"}, std::pair{Kind::Skill, "skill"},
    std::pair{Kind::Interrupt, "interrupt"}, std::pair{Kind::Defend, "defend"}, std::pair{Kind::Escape, "escape"},
    std::pair{Kind::Item, "item"}, std::pair{Kind::Pet, "pet"}, std::pair{Kind::Transform, "transform"},
};

const char* KindName(Kind kind)
{
    for (const auto& [value, name] : kActionKinds) if (kind == value) return name;
    return "wait";
}

Kind ActionKind(const Node& argument)
{
    const auto text = Text(argument);
    for (const auto& [value, name] : kActionKinds) if (text == name) return value;
    throw InvalidArgument{};
}

const char* AimName(tactical::Aim aim)
{
    switch (aim) {
    case tactical::Aim::Enemy: return "enemy";
    case tactical::Aim::Ally: return "ally";
    case tactical::Aim::Ground: return "ground";
    case tactical::Aim::Automatic: return "automatic";
    }
    return "unknown";
}

const char* ShapeName(tactical::Shape shape)
{
    switch (shape) {
    case tactical::Shape::Single: return "single";
    case tactical::Shape::Circle: return "circle";
    case tactical::Shape::Line: return "line";
    case tactical::Shape::Fan: return "fan";
    case tactical::Shape::All: return "all";
    }
    return "unknown";
}

Node Area(const tactical::Area& area)
{
    auto result = Object();
    result["shape"] = String(ShapeName(area.shape));
    result["diameter"] = Integer(area.diameter);
    result["width"] = Integer(area.width);
    result["length"] = Integer(area.length);
    result["radius"] = Integer(area.radius);
    result["centered_row"] = Boolean(area.centeredRow);
    result["unit_target"] = Boolean(area.unitTarget);
    result["grid_length"] = Boolean(area.gridLength);
    result["from_template"] = Boolean(area.fromTemplate);
    if (area.offsetsByDirection) {
        auto directions = Array();
        for (const auto& direction : *area.offsetsByDirection) {
            auto offsets = Array();
            for (const auto& [x, y] : direction) {
                auto offset = Array();
                offset.push_back(Integer(x));
                offset.push_back(Integer(y));
                offsets.push_back(offset);
            }
            directions.push_back(offsets);
        }
        result["offsets_by_direction"] = directions;
    }
    return result;
}

Node Timing(const tactical::Timing& timing)
{
    auto result = Object();
    result["at"] = Identity(timing.at);
    result["order"] = Identity(timing.order);
    result["at_estimated"] = Boolean(timing.atEstimated);
    if (timing.releaseAt) {
        result["release_at"] = Identity(*timing.releaseAt);
        result["release_order"] = Identity(timing.releaseOrder);
    }
    return result;
}

Node Unit(const tactical::Unit& unit)
{
    auto result = Object();
    result["id"] = Integer(unit.id);
    result["owner"] = Integer(unit.owner);
    if (unit.master >= 0 || unit.petSlot >= 0) result["master"] = Integer(tactical::PetMaster(unit));
    if (unit.petSlot >= 0) result["pet_slot"] = Integer(unit.petSlot);
    if (unit.petCapacity) result["pet_capacity"] = Integer(unit.petCapacity);
    result["cell"] = Integer(unit.cell);
    result["size"] = Integer(unit.size);
    result["actions"] = Integer(unit.actions);
    result["facing"] = Integer(unit.facing);
    result["enemy"] = Boolean(unit.enemy);
    result["mercenary"] = Boolean(unit.mercenary);
    if (unit.mercenarySlot > 0) {
        result["mercenary_slot"] = Integer(unit.mercenarySlot);
        result["mercenary_job_family"] = Integer(unit.mercenaryJob);
    }
    result["name"] = Wide(unit.name);
    result["graphic"] = Integer(unit.graphic);
    result["hp"] = Integer(unit.hp);
    result["max_hp"] = Integer(unit.maxHp);
    result["mp"] = Integer(unit.mp);
    result["max_mp"] = Integer(unit.maxMp);
    result["cp"] = Integer(unit.cp);
    result["max_cp"] = Integer(unit.maxCp);
    result["range"] = Integer(unit.range);
    result["defending"] = Boolean(unit.defending);
    result["escaped"] = Boolean(unit.escaped);
    result["revivable"] = Boolean(unit.revivable);
    result["protection"] = Unsigned(unit.protection);
    result["pet_trait"] = Integer(unit.petTrait);
    result["pet_shield"] = Integer(unit.petShield);
    if (unit.petTrait) {
        const auto trait = tactical::PetTrait(unit.petTrait);
        result["pet_trait_name"] = Wide(trait.name);
        result["pet_trait_description"] = Wide(trait.description);
    }
    result["ailments"] = Unsigned(unit.ailments);
    result["transform_mode"] = Integer(unit.transformMode);
    result["transformed"] = Boolean(unit.transformed);
    result["timing"] = Timing(unit.timing);
    return result;
}

struct BattleRouteIdentity {
    tactical::ControlIdentity source;
    std::uint64_t controllerId;
    std::uint64_t modeEpoch;
    std::uint64_t revision;
    bool centralized;

    bool operator==(const BattleRouteIdentity&) const = default;
};

std::optional<BattleRouteIdentity> CurrentBattleRoute(const tactical::ControlContext& control)
{
    if (!control.presentationSession || !control.commandSession) return std::nullopt;
    const auto& display = control.presentationSession->Tactical().latest;
    const auto source = tactical::GetControlIdentity(*control.commandSession);
    if (!display || !source) return std::nullopt;
    return BattleRouteIdentity{*source, control.controllerId, control.modeEpoch, display->revision,
        control.centralized};
}

Node BattleRouteProjection(const BattleRouteIdentity& identity)
{
    const auto& source = identity.source;
    auto result = Object();
    result["server_instance"] = String(source.serverInstance.front() == '\0' ? std::string{}
        : std::string(source.serverInstance.begin(), source.serverInstance.end()));
    result["command_session_id"] = Identity(source.sessionId);
    result["connection_id"] = Identity(source.connectionId);
    result["binding_epoch"] = Identity(source.bindingEpoch);
    result["command_owner"] = Integer(source.owner);
    result["controller_session_id"] = Identity(identity.controllerId);
    result["mode_epoch"] = Identity(identity.modeEpoch);
    result["revision"] = Identity(identity.revision);
    result["centralized"] = Boolean(identity.centralized);
    return result;
}

Node TacticalControlProjection(const tactical::ControlContext& control)
{
    auto result = Object();
    result["centralized"] = Boolean(control.centralized);
    result["synchronized"] = Boolean(control.synchronized);
    result["is_controller"] = Boolean(control.isController);
    result["controller_session_id"] = control.controllerId ? Identity(control.controllerId) : Null();
    const auto route = CurrentBattleRoute(control);
    result["command_session_id"] = route ? Identity(route->source.sessionId) : Null();
    result["command_owner"] = route ? Integer(route->source.owner) : Null();
    result["identity"] = route ? BattleRouteProjection(*route) : Null();
    return result;
}

Node TacticalBattle(session::ClientSession& session)
{
    auto result = Success();
    const auto& battle = session.Tactical();
    const auto control = tactical::ResolveControl(session);
    const auto& commandBattle = control.commandSession ? control.commandSession->Tactical() : battle;
    result["control"] = TacticalControlProjection(control);
    result["mode"] = String("tactical");
    result["active"] = Boolean(battle.Active());
    result["ending"] = Boolean(battle.ending);
    // 离场时 latest 已释放，演出仍按原快照运行。让 MCP 能独立核实击飞和普通倒地。
    if (battle.view && battle.view->playback) {
        auto flying = Array();
        for (const auto& defeat : battle.view->playback->defeats) {
            if (defeat.bounce && defeat.bounce->started) flying.push_back(Integer(defeat.unit));
        }
        result["flying_units"] = flying;
    }
    result["submitted"] = Boolean(commandBattle.submitted);
    result["feedback"] = Wide(commandBattle.feedback);
    const bool ready = tactical::CommandFrameReady(session);
    result["can_submit"] = Boolean(ready);
    if (!battle.latest) return result;
    const auto& state = *battle.latest;
    result["lease"] = Identity(state.lease);
    result["wave"] = Identity(state.wave);
    result["sequence"] = Identity(state.sequence);
    result["revision"] = Identity(state.revision);
    result["now"] = Identity(state.now);
    result["actor"] = Integer(state.active);
    result["owner"] = Integer(state.owner);
    result["mercenary_actors"] = Boolean(state.mercenaryActors);
    if (state.multiPet) {
        result["multi_pet"] = Boolean(true);
        auto holds = Array();
        for (const int id : state.seatHolds) holds.push_back(Integer(id));
        result["seat_holds"] = holds;
    }
    result["width"] = Integer(tactical::kBoardWidth);
    result["height"] = Integer(tactical::kBoardWidth);
    result["movement"] = Integer(state.movement);
    result["timeout"] = Integer(state.timeout);
    result["remaining_at_snapshot"] = Integer(state.remaining);
    result["remaining_ms"] = Integer(tactical::CommandRemainingMs(commandBattle));
    result["opening"] = Boolean(state.opening);

    auto units = Array();
    for (const auto& unit : state.units) units.push_back(Unit(unit));
    result["units"] = units;
    auto blocked = Array();
    for (int cell = 0; cell < tactical::kBoardCells; ++cell) {
        if (state.blocked.test(static_cast<std::size_t>(cell))) blocked.push_back(Integer(cell));
    }
    result["blocked"] = blocked;

    auto casts = Array();
    for (const auto& cast : state.casts) {
        auto entry = Object();
        entry["actor"] = Integer(cast.unit);
        entry["target"] = Integer(cast.target);
        entry["cell"] = Integer(cast.cell);
        entry["tech"] = Integer(cast.tech);
        entry["release_at"] = Identity(cast.releaseAt);
        entry["release_order"] = Identity(cast.releaseOrder);
        entry["next_at"] = Identity(cast.nextAt);
        casts.push_back(entry);
    }
    result["casts"] = casts;
    if (state.action) {
        const auto& action = *state.action;
        auto last = Object();
        last["kind"] = String(KindName(action.kind));
        last["phase"] = Integer(static_cast<int>(action.phase));
        last["actor"] = Integer(action.unit);
        last["target"] = Integer(action.target);
        last["cell"] = Integer(action.cell);
        last["tech"] = Integer(action.tech);
        auto path = Array();
        for (const int cell : action.path) path.push_back(Integer(cell));
        last["path"] = path;
        auto bounce = Array();
        for (const auto& impact : action.bounceOut) {
            auto detail = Object();
            detail["unit"] = Integer(impact.unit);
            detail["source"] = Integer(impact.source);
            bounce.push_back(detail);
        }
        last["bounce_out"] = bounce;
        result["last_action"] = last;
    }
    if (state.atBonus) {
        const auto& track = *state.atBonus;
        auto bonus = Object();
        bonus["cursor"] = Identity(track.cursor);
        bonus["current"] = Integer(track.current);
        auto slots = Array();
        for (const auto type : track.slots) slots.push_back(Wide(tactical::AtBonusLabel(type)));
        bonus["slots"] = slots;
        result["at_bonus"] = bonus;
    }

    const auto& actionState = control.synchronized && commandBattle.latest ? *commandBattle.latest : state;
    const auto* acting = tactical::FindUnit(actionState, actionState.active);
    const auto numbers = [](const auto& values) {
        auto list = Array();
        for (const int number : values) list.push_back(Integer(number));
        return list;
    };
    result["trait_events"] = numbers(state.traitEvents);
    auto history = Array();
    for (const auto& record : battle.traitHistory) {
        auto entry = Object();
        entry["revision"] = Identity(record.revision);
        entry["events"] = numbers(record.events);
        history.push_back(entry);
    }
    result["trait_history"] = history;
    result["trait_paths"] = Boolean(actionState.traitPaths);
    result["trait_moves"] = numbers(actionState.traitMoves);
    result["trait_attacks"] = numbers(actionState.traitAttacks);
    result["trait_choices"] = numbers(actionState.traitChoices);
    result["trait_choice_kind"] = acting && !actionState.traitChoices.empty()
        ? String(KindName(tactical::PetTraitCommand(acting->petTrait))) : Null();
    const auto markOption = [&](Node& entry, Kind kind, int tech) {
        if (acting && actionState.traitChoices.empty() && tactical::PetTraitOption(acting->petTrait, kind, tech))
            entry["trait_option_key"] = Identity(86);
    };
    auto actions = Array();
    for (const auto& [kind, name] : kActionKinds) {
        if (kind == Kind::Skill || kind == Kind::Item || kind == Kind::Pet) continue;
        auto entry = Object();
        entry["kind"] = String(name);
        entry["available"] = Boolean(ready && tactical::ActionAvailable(session, {kind}));
        markOption(entry, kind, 0);
        actions.push_back(entry);
    }
    if (const auto* actor = acting) {
        for (const auto& skill : actor->skills) {
            auto entry = Object();
            entry["kind"] = String("skill");
            entry["tech"] = Integer(skill.tech);
            entry["name"] = Wide(skill.name);
            entry["level"] = Integer(skill.level);
            entry["skill_slot"] = Integer(skill.skillSlot);
            entry["sub_slot"] = Integer(skill.subSlot);
            const tactical::Prediction* forecast = nullptr;
            if (actionState.preview) {
                const auto& predictions = actionState.preview->skills;
                const auto found = std::ranges::find(predictions, skill.tech, &tactical::Prediction::tech);
                if (found != predictions.end()) forecast = &*found;
            }
            entry["aim"] = String(AimName(forecast ? forecast->aim : skill.aim));
            entry["range"] = Integer(forecast ? forecast->range : skill.range);
            entry["move"] = Boolean(skill.move);
            entry["move_bonus"] = Integer(skill.moveBonus);
            entry["unlimited_range"] = Boolean(forecast ? forecast->unlimitedRange : skill.unlimitedRange);
            entry["cast"] = Integer(skill.cast);
            entry["recovery"] = Integer(skill.recovery);
            entry["area"] = Area(forecast && forecast->area.fromTemplate ? forecast->area : skill.area);
            entry["mp"] = (forecast ? forecast->mpKnown : skill.mpKnown) ? Integer(forecast ? forecast->mp : skill.mp) : Null();
            entry["cp"] = (forecast ? forecast->cpKnown : skill.cpKnown) ? Integer(forecast ? forecast->cp : skill.cp) : Null();
            if (forecast) entry["timing"] = Timing(forecast->timing);
            entry["available"] = Boolean(ready && tactical::ActionAvailable(session, {Kind::Skill, skill.tech}));
            markOption(entry, Kind::Skill, skill.tech);
            actions.push_back(entry);
        }
    }
    if (actionState.bagPage) result["bag_page"] = Integer(*actionState.bagPage);
    if (actionState.bagPages) result["bag_pages"] = Integer(*actionState.bagPages);
    result["pending_bag_page"] = commandBattle.pendingBagPage ? Integer(*commandBattle.pendingBagPage) : Null();
    if (actionState.items) {
        for (const auto& item : *actionState.items) {
            auto entry = Object();
            entry["kind"] = String("item");
            entry["tech"] = Integer(item.slot);
            entry["key"] = Identity(item.key);
            entry["type"] = Integer(static_cast<int>(item.type));
            entry["range"] = Integer(item.range);
            if (!item.name.empty()) entry["name"] = Wide(item.name);
            if (item.graphic > 0) entry["graphic"] = Integer(item.graphic);
            if (item.count > 0) entry["count"] = Integer(item.count);
            entry["available"] = Boolean(ready && tactical::ActionAvailable(session,
                {Kind::Item, item.slot, item.key, actionState.bagPage.value_or(-1)}));
            actions.push_back(entry);
        }
    }
    if (actionState.pets) {
        for (const auto& pet : *actionState.pets) {
            auto entry = Object();
            entry["kind"] = String("pet");
            entry["tech"] = Integer(pet.slot);
            entry["key"] = Identity(pet.key);
            entry["cell"] = Integer(pet.cell);
            if (!pet.name.empty()) entry["name"] = Wide(pet.name);
            if (pet.graphic > 0) entry["graphic"] = Integer(pet.graphic);
            if (actionState.multiPet) {
                entry["target"] = Integer(pet.out);
                auto recipients = Array();
                for (const int id : pet.giveTo) recipients.push_back(Integer(id));
                entry["give_to"] = recipients;
            }
            entry["available"] = Boolean(ready && tactical::ActionAvailable(session,
                {Kind::Pet, pet.slot, pet.key, -1, pet.out}));
            actions.push_back(entry);
        }
    }
    result["actions"] = actions;
    return result;
}

Node Battle(session::ClientSession& session)
{
    const auto& scene = session.WorldScene();
    if (session.Tactical().Active() || session.Tactical().view) return TacticalBattle(session);
    auto result = Success();
    const bool legacy = scene.sceneType == 10 || scene.battle.entryPending != 0;
    result["mode"] = String(legacy ? "legacy" : "none");
    result["active"] = Boolean(legacy);
    result["can_submit"] = Boolean(false);
    if (!legacy) return result;

    const auto& battle = scene.battle;
    result["turn"] = Unsigned(battle.turn);
    result["actor"] = Integer(battle.currentPosition);
    result["command_state"] = Integer(battle.commandState);
    result["countdown"] = Integer(battle.countdownSecond);
    result["entry_pending"] = Boolean(battle.entryPending != 0);
    auto units = Array();
    for (std::size_t slot = 0; slot < battle.entries.size(); ++slot) {
        const auto* unit = battle.entries[slot];
        if (!unit || unit->deathFlag != 0) continue;
        auto entry = Object();
        entry["id"] = Unsigned(slot);
        entry["name"] = Wide(unit->displayName);
        entry["screen_x"] = Integer(unit->x);
        entry["screen_y"] = Integer(unit->y);
        units.push_back(entry);
    }
    result["units"] = units;
    return result;
}

struct BattleCommandIdentity {
    std::uint64_t lease;
    std::uint64_t wave;
    std::uint64_t sequence;
    int actor;
    std::optional<BattleRouteIdentity> route;
};

BattleRouteIdentity ReadBattleRoute(const Node& argument, std::uint64_t lease)
{
    Keys(argument, {"server_instance", "command_session_id", "connection_id", "binding_epoch",
        "command_owner", "controller_session_id", "mode_epoch", "revision", "centralized"});
    tactical::ControlIdentity source{Identity(argument["command_session_id"]), Identity(argument["connection_id"]),
        Identity(argument["binding_epoch"]), Int(argument["command_owner"], 0, tactical::kBattleSlots - 1),
        {}, lease};
    const auto server = Text(argument["server_instance"]);
    if (!server.empty()) {
        if (server.size() != source.serverInstance.size() || !std::ranges::all_of(server, [](char ch) {
            return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f');
        })) throw InvalidArgument{};
        std::ranges::copy(server, source.serverInstance.begin());
    }
    if (!argument["centralized"]) throw InvalidArgument{};
    return {source, Identity(argument["controller_session_id"]), Identity(argument["mode_epoch"]),
        Identity(argument["revision"]), OptionalBool(argument["centralized"])};
}

BattleCommandIdentity ReadBattleCommandIdentity(const Node& arguments)
{
    const auto lease = Identity(arguments["lease"]);
    const auto control = arguments["control"];
    return {lease, Identity(arguments["wave"]), Identity(arguments["sequence"]),
        Int(arguments["actor"], 0, tactical::kBattleSlots - 1),
        control ? std::optional{ReadBattleRoute(control, lease)} : std::nullopt};
}

std::optional<Node> BattleCommandFailure(session::ClientSession& session, const BattleCommandIdentity& identity)
{
    const auto& scene = session.WorldScene();
    const auto& battle = session.Tactical();
    if (!battle.latest) {
        if (scene.sceneType == 10 || scene.battle.entryPending != 0) {
            return Failure("LEGACY_BATTLE_UNSUPPORTED", "当前原版回合战斗只提供状态读取。");
        }
        return Failure("BATTLE_UNAVAILABLE", "当前没有可提交指令的战棋状态。");
    }
    const auto& latest = *battle.latest;
    if (latest.lease != identity.lease || latest.wave != identity.wave
        || latest.sequence != identity.sequence || latest.active != identity.actor) {
        return Failure("STALE_BATTLE", "战斗租约、波次、序列或当前行动者已变化。");
    }
    const auto control = tactical::ResolveControl(session);
    if (!identity.route && control.centralized) {
        return Failure("BATTLE_CONTROL_REQUIRED", "集中操作须传入最新战棋控制身份。");
    }
    if (identity.route && identity.route != CurrentBattleRoute(control)) {
        return Failure("STALE_BATTLE_CONTROL", "战棋控制身份已变化，请重新读取同一帧的战斗状态。");
    }
    if (!WorldReady(session) || !tactical::CommandFrameReady(session)) {
        return Failure("BATTLE_NOT_READY", "当前战棋画面尚未开放该回合的指令。");
    }
    return std::nullopt;
}

Node BattleAction(session::ClientSession& session, const Node& arguments, bool preview = false)
{
    Keys(arguments, {"lease", "wave", "sequence", "actor", "control", "kind", "target", "tech", "key"});
    const auto identity = ReadBattleCommandIdentity(arguments);
    const Kind kind = ActionKind(arguments["kind"]);
    const auto targetArg = arguments["target"];
    const auto techArg = arguments["tech"];
    const auto keyArg = arguments["key"];
    const int target = targetArg ? Int(targetArg, -1) : -1;
    const int tech = techArg ? Int(techArg, 0) : 0;
    const auto key = keyArg ? Identity(keyArg) : 0;
    if (kind == Kind::Item || kind == Kind::Pet) {
        if (key == 0 || (kind == Kind::Item && (tech < 8 || tech > 27))
            || (kind == Kind::Pet && (!techArg || (tech > 4 && (tech < 255 || tech >= 256 + tactical::kBattleSlots)))))
            throw InvalidArgument{};
    } else if ((keyArg && (key != 86 || (kind != Kind::Attack && kind != Kind::Skill)))
        || (kind == Kind::Skill ? !techArg : tech != 0)) {
        throw InvalidArgument{};
    }

    if (const auto failure = BattleCommandFailure(session, identity)) return *failure;
    auto* source = tactical::CommandSession(session);
    if (!source) return Failure("BATTLE_NOT_READY", "当前战棋画面尚未开放该回合的指令。");
    const auto& latest = *source->Tactical().latest;
    if (keyArg && (kind == Kind::Attack || kind == Kind::Skill)) {
        const auto* actor = tactical::FindUnit(latest, latest.active);
        if (!actor || !latest.traitChoices.empty() || !tactical::PetTraitOption(actor->petTrait, kind, tech))
            throw InvalidArgument{};
    }
    const auto control = TacticalControlProjection(tactical::ResolveControl(session));
    const tactical::ActionChoice choice{kind, tech, key, latest.bagPage.value_or(-1), kind == Kind::Pet ? target : -1};
    if (preview) {
        auto result = Success();
        result["control"] = control;
        result["remaining_ms"] = Integer(tactical::CommandRemainingMs(source->Tactical()));
        result["kind"] = String(KindName(kind));
        result["source"] = String("client_preview");
        const auto options = tactical::PreviewControlAction(session, choice,
            targetArg ? std::optional<int>{target} : std::nullopt);
        using Target = tactical::ActionPreview::Target;
        const bool available = !options.targets.empty();
        result["available"] = Boolean(available);
        if (!available) {
            const auto why = tactical::ActionUnavailableReason(session, choice);
            result["reason"] = why.empty() ? String("NO_LEGAL_TARGET") : Wide(why);
        }
        result["target_type"] = !available ? Null() : String(options.type == Target::Cell ? "cell" :
            options.type == Target::Unit || (kind == Kind::Pet && target >= 0) ? "unit" :
            options.type == Target::Mode ? "mode" : "none");
        auto targets = Array();
        for (const auto id : options.targets) targets.push_back(Integer(id));
        result["targets"] = targets;
        if (targetArg) {
            result["target_valid"] = Boolean(options.detail.has_value());
            if (!options.detail && available) result["reason"] = String("TARGET_NOT_SELECTABLE");
        }
        if (options.detail && (options.type == Target::Cell || options.type == Target::Unit)) {
            const auto& hl = *options.detail;
            const auto cells = [](const auto& mask) {
                auto values = Array();
                for (int cell = 0; cell < tactical::kBoardCells; ++cell)
                    if (mask.test(cell)) values.push_back(Integer(cell));
                return values;
            };
            auto path = Array();
            for (const int cell : hl.path) path.push_back(Integer(cell));
            result["path"] = path;
            result["steps"] = hl.path.empty() ? Null() : Unsigned(hl.path.size() - 1);
            result["area"] = cells(hl.area);
            result["affected_cells"] = cells(hl.affected);
            result["target_cells"] = cells(hl.targetCells);
            result["origin"] = Integer(hl.originCell);
        }
        return result;
    }
    if (!tactical::SubmitControlAction(session, choice, target)) {
        return Failure("ACTION_UNAVAILABLE", "原战棋界面未接受该动作或目标。");
    }
    auto result = Success("queued");
    result["control"] = control;
    return result;
}

std::optional<tactical::MenuAction> BattleMenuAction(std::string_view name)
{
    using Action = tactical::MenuAction;
    if (name == "commands") return Action::Commands;
    if (name == "skills") return Action::Skills;
    if (name == "crafts") return Action::Crafts;
    if (name == "magic") return Action::Magic;
    if (name == "back") return Action::Back;
    if (name == "attack") return Action::Attack;
    if (name == "move") return Action::Move;
    if (name == "skill") return Action::Skill;
    if (name == "items") return Action::Items;
    if (name == "pets") return Action::Pets;
    return std::nullopt;
}

struct BattleHudAction {
    std::string_view name;
    int windowId;
    bool open;
};

constexpr std::array<BattleHudAction, 6> kBattleHudActions {{
    {"attributes_open", ui::WindowId_PlayerAttributes, true},
    {"attributes_close", ui::WindowId_PlayerAttributes, false},
    {"chat_open", ui::WindowId_Chat, true},
    {"chat_close", ui::WindowId_Chat, false},
    {"settings_open", ui::WindowId_Settings, true},
    {"settings_close", ui::WindowId_Settings, false},
}};

bool ApplyBattleHudAction(session::ClientSession& session, const BattleHudAction& action)
{
    const auto& hud = session.UiFrame().tacticalHud;
    if (!hud.active || !ui::WindowRuntime_UsesTacticalHud(session)) return false;
    if (action.windowId == ui::WindowId_Chat) {
        if (hud.chatExpanded != action.open) ui::detail::WindowRuntime_ToggleTacticalChat(session);
        return hud.chatExpanded == action.open;
    }

    const auto* window = ui::WindowRuntime_FindInstance(session, action.windowId);
    if (VisibleWindow(window, session) == action.open) return true;
    if (action.open) {
        // 和原开窗动画完成时进入同一个原生窗口创建入口。
        return !window && VisibleWindow(ui::WindowRuntime_Open(session, action.windowId), session);
    }
    ui::CgWindowClose(session, action.windowId);
    return !VisibleWindow(window, session);
}

Node BattleUi(session::ClientSession& session, const Node& arguments)
{
    Keys(arguments, {"lease", "wave", "sequence", "actor", "control", "action", "tech"});
    const auto identity = ReadBattleCommandIdentity(arguments);
    const auto name = Text(arguments["action"]);
    const auto action = BattleMenuAction(name);
    const bool resetCamera = name == "camera_reset";
    const auto hud = std::find_if(kBattleHudActions.begin(), kBattleHudActions.end(),
        [&](const BattleHudAction& candidate) { return candidate.name == name; });
    if (!action && !resetCamera && hud == kBattleHudActions.end()) throw InvalidArgument{};
    const auto techArg = arguments["tech"];
    if ((action == tactical::MenuAction::Skill) != static_cast<bool>(techArg)) throw InvalidArgument{};
    const int tech = techArg ? Int(techArg, 0) : 0;
    if (const auto failure = BattleCommandFailure(session, identity)) return *failure;

    if (resetCamera) {
        if (!tactical::ResetTacticalCamera(session))
            return Failure("CAMERA_UNAVAILABLE", "当前战棋镜头无法复位。");
        return Success("queued");
    }
    if (hud != kBattleHudActions.end()) {
        if (!ApplyBattleHudAction(session, *hud))
            return Failure("HUD_UNAVAILABLE", "当前战棋 HUD 无法切换该窗口。");
        return Success("applied");
    }

    using tactical::MenuActionResult;
    switch (tactical::ApplyMenuAction(session, *action, tech)) {
    case MenuActionResult::Applied: break;
    case MenuActionResult::NotReady:
        return Failure("BATTLE_NOT_READY", "当前战棋画面尚未开放该回合的指令。");
    case MenuActionResult::Unavailable:
        return Failure("MENU_UNAVAILABLE", "当前战棋界面无法打开该菜单或预览所选动作。");
    case MenuActionResult::AutomaticTarget:
        return Failure("AUTOMATIC_TARGET", "该技能使用自动目标，无法进入手选目标预览。");
    }

    const auto& controls = *session.Tactical().controls;
    auto result = Success("applied");
    auto menus = Object();
    menus["commands"] = Boolean(controls.commands);
    menus["skills"] = Boolean(controls.skills);
    menus["skillCategory"] = String(controls.skillMenu == tactical::SkillMenu::Magic ? "magic" : "crafts");
            menus["mercenary_tactics_open"] = Boolean(tactical::MercenaryTacticsOpen(controls));
            if (controls.mercenaryAuto) {
                const auto bounds = tactical::MercenaryTacticsBounds();
                auto editor = Object();
                editor["x"] = Integer(bounds.left);
                editor["y"] = Integer(bounds.top);
                editor["width"] = Integer(bounds.right - bounds.left);
                editor["height"] = Integer(bounds.bottom - bounds.top);
                menus["mercenary_tactics"] = editor;
            }
    menus["magicSchool"] = Integer(controls.magicSchool);
    menus["option"] = controls.optionMenu ? String(KindName(*controls.optionMenu)) : Null();
    result["menus"] = menus;
    result["selection"] = Null();
    if (controls.selection) {
        auto selection = Object();
        selection["kind"] = String(KindName(controls.selection->kind));
        selection["tech"] = Integer(controls.selection->tech);
        result["selection"] = selection;
    }
    return result;
}

const char* WindowName(int id)
{
    switch (id) {
    case ui::WindowId_Dialog: return "dialogue";
    case ui::WindowId_BattlePets: return "battle_pets";
    case ui::WindowId_Bank: return "bank";
    case ui::WindowId_TextList: return "text_list";
    case ui::WindowId_ShopChoice: return "shop_choice";
    case ui::WindowId_Shop: return "shop";
    default: return "window";
    }
}

Node WindowRect(const ui::WindowInstance& window, session::ClientSession& session)
{
    std::int32_t left, top, right, bottom;
    if (!ui::WindowRuntime_HudWindowRect(session, window, left, top, right, bottom)) return {};
    auto result = Object();
    result["id"] = Integer(window.id);
    result["name"] = String(WindowName(window.id));
    result["generation"] = Unsigned(window.generation);
    result["layer"] = Integer(window.layer);
    result["x"] = Integer(left);
    result["y"] = Integer(top);
    result["width"] = Integer(right - left);
    result["height"] = Integer(bottom - top);
    return result;
}

Node Point(tactical::ViewPoint point)
{
    auto result = Object();
    result["x"] = Number(point.x);
    result["y"] = Number(point.y);
    return result;
}

Node ShopObservation(session::ClientSession& session)
{
    auto result = Success();
    const auto* window = ui::WindowRuntime_FindInstance(session, ui::WindowId_Shop);
    const auto& dialog = session.WorldScene().npcDialog;
    const bool visible = WorldReady(session) && dialog.type >= 0 && VisibleWindow(window, session);
    result["active"] = Boolean(visible);
    if (!visible) return result;
    const auto& native = session.UiFrame().native;
    const auto& shop = native.shop;
    result["mode"] = Integer(native.material.shopMode);
    result["request"] = Integer(dialog.request);
    result["target"] = Integer(dialog.target);
    result["title"] = Wide(native.npcDialogLines[0].text);
    result["balance_text"] = Wide(shop.moneyText);
    result["total"] = Integer(shop.total);
    result["scroll"] = Integer(shop.scroll);
    auto rows = Array();
    for (std::size_t i = 0; i < shop.items.size() && static_cast<int>(i) < shop.itemCount; ++i) {
        const auto& item = shop.items[i];
        if (!item.used) continue;
        auto row = Object();
        row["row"] = Unsigned(i);
        row["name"] = Wide(item.name);
        row["image"] = Integer(item.imageNo);
        row["price"] = Integer(item.price);
        row["maximum"] = Integer(item.maximum);
        row["selected"] = Integer(item.selected);
        row["allowed"] = Boolean(item.allowed != 0);
        rows.push_back(row);
    }
    result["rows"] = rows;
    return result;
}

// 聚合读取在一次客户端主线程请求内完成，避免跨帧拼接人物、对话与行动权。
// 只供本机受限桥核对，模型侧投影不提供线路和登记号。
Node PlaytestBinding(session::ClientSession& session)
{
    auto& connection = session.Connection();
    const auto& request = connection.LoginRequests();
    const auto slot = static_cast<std::size_t>(request.selectedCharacterIndex);
    const auto& scene = session.WorldScene();
    if (!Connected(session) || !connection.LoginAccepted() || slot >= request.characters.size() ||
        !scene.player || !scene.player->action || (scene.sceneType != 9 && scene.sceneType != 10)) return Null();
    const auto& role = request.characters[slot];
    const auto transport = connection.PollConnection();
    if (!transport.id || transport.id != connection.Id() || transport.endpoint.empty() ||
        role.name.empty() || role.name != scene.player->name || role.registNumber < 0) return Null();
    auto binding = Object();
    binding["endpoint"] = Wide(transport.endpoint);
    binding["line"] = Integer(request.selectedServerIndex);
    // Local matching key only. Never forward account names or credentials to the pilot.
    if (request.account.empty()) return Null();
    std::uint64_t accountTag = 14695981039346656037ULL;
    for (const auto ch : request.account) {
        accountTag ^= static_cast<std::uint16_t>(ch);
        accountTag *= 1099511628211ULL;
    }
    binding["account_tag"] = Identity(accountTag);
    binding["registration"] = Integer(role.registNumber);
    binding["slot"] = Integer(static_cast<int>(slot));
    binding["connection"] = Identity(transport.id);
    binding["entry"] = Identity(request.characterLoginAttempt);
    return binding;
}

bool ActionFieldReady(session::ClientSession& session)
{
    const auto& s=session.WorldScene();
    return WorldReady(session) && !session.Disconnected() && !session.Tactical().Active() && !s.battle.entryPending &&
        s.npcDialog.type<0 && !s.map.waitingForRectangleData && !s.movement.transitionRequestPending &&
        !s.movement.directionalTransitionPending && !s.movement.pathCount && !s.movement.pathRebuildPending &&
        !s.movement.pendingDirectionCount && !s.map.movementStepXBits && !s.map.movementStepYBits &&
        !VisibleWindow(ui::WindowRuntime_FindInstance(session,session.UiFrame().extension.focusedWindow),session) &&
        !script::getAutoCopliotState(session);
}

Node WalkRoute(session::ClientSession& session, const Node& args)
{
    if (OptionalBool(args["cancel"])) {
        Keys(args,{"cancel"});
        script::ShortRouteStatus(session,true);
        return Success("applied");
    }
    Keys(args,{"x","y","expected_floor","expected_x","expected_y","path","approach","segment"});
    if (!MatchesFieldOrigin(session,args) || !ActionFieldReady(session)) return Failure("STALE_POSITION","出发位置已变化");
    const int x=Int(args["x"],0,INT16_MAX),y=Int(args["y"],0,INT16_MAX);
    const auto& map=session.WorldScene().map;
    const int radius=OptionalBool(args["approach"]) ? 1 : 0;
    if (OptionalBool(args["segment"])) {
        if (args["path"]) return Failure("INVALID_ARGUMENT","远程规划仅供预览");
        const auto segment=script::NavigationSegment(session,x,y,radius!=0);
        if (segment.empty()) return Failure("BLOCKED_CELL","没有可核验的导航路段");
        auto cells=Array();
        for (const auto& [cx,cy]:segment) {
            auto cell=Array();cell.push_back(Integer(cx));cell.push_back(Integer(cy));cells.push_back(cell);
        }
        auto result=Success("observed");
        result["path"]=cells;
        return result;
    }
    if (std::abs(x-map.crypt->playerX.Peek())>32+radius || std::abs(y-map.crypt->playerY.Peek())>32+radius)
        return Failure("BLOCKED_CELL","超出本段移动距离");
    std::vector<std::pair<int,int>> path;
    for (int dy=-radius;dy<=radius;++dy) for (int dx=-radius;dx<=radius;++dx) {
        if (radius && !dx && !dy) continue;
        auto candidate=script::ShortRoute(session,x+dx,y+dy,false);
        if (candidate.empty() || (!path.empty() && path.size()<=candidate.size())) continue;
        if (radius && std::find(candidate.begin(),candidate.end(),std::pair{x,y})!=candidate.end()) continue;
        path=std::move(candidate);
    }
    if (path.empty()) return Failure("BLOCKED_CELL","没有已知且可安全抵达的路径");
    auto points=Array();
    const auto expected=args["path"];
    if (expected && (!expected.IsSequence() || expected.size()!=path.size()))
        return Failure("STALE_POSITION","路径已变化");
    std::size_t index=0;
    for (const auto& [cx,cy]:path) {
        if (expected) {
            const auto pair=expected[index++];
            if (!pair.IsSequence() || pair.size()!=2 || Int(pair[0])!=cx || Int(pair[1])!=cy)
                return Failure("STALE_POSITION","路径已变化");
        }
        auto cell=Array();cell.push_back(Integer(cx));cell.push_back(Integer(cy));points.push_back(cell);
    }
    if (expected && script::ShortRoute(session,path.back().first,path.back().second,true)!=path) return Failure("BLOCKED_CELL","路径不可用");
    auto result=Success(expected ? "queued" : "observed");
    result["path"]=points;
    return result;
}

Node EquipItem(session::ClientSession& session, const Node& args)
{
    Keys(args,{"source","target","source_version","target_version","expected_floor","expected_x","expected_y"});
    if (!MatchesFieldOrigin(session,args) || !ActionFieldReady(session)) return Failure("STALE_POSITION","当前不可换装");
    const auto& items=session.WorldScene().playerItems;
    const int end=std::min(99,static_cast<int>(items.size())-1);
    const int from=Int(args["source"],0,end),to=Int(args["target"],0,end);
    const auto& a=items[from];const auto& b=items[to];
    if (!((from==2 && to>=8 && !b.used) || (from>=8 && to==2)) || !a.used ||
        !a.observationVersion || a.observationVersion!=Identity(args["source_version"]) ||
        (b.used ? b.observationVersion : 0)!=Identity(args["target_version"]) ||
        a.itemType<0 || a.itemType>6 || a.count>1 ||
        (b.used && (b.itemType<0 || b.itemType>6 || !b.observationVersion || b.itemId==a.itemId)) ||
        (from>=8 && items[3].used))
        return Failure("STALE_EQUIPMENT","装备、槽位或副手状态已变化");
    if (session.Connection().MoveItemStackRequest(from,to,-1)!=network::SendResult::Queued)
        return Failure("EQUIPMENT_NOT_QUEUED","原背包装备操作未入队");
    return Success("queued");
}

#include "GameAutomationArcane.inl"

Node PlaytestSnapshot(session::ClientSession& session, const Node& arguments)
{
    Keys(arguments, {"inventory","arcane"});
    auto result = Success();
    const auto& scene = session.WorldScene();
    const auto& move = scene.movement;
    const auto& battle = session.Tactical();
    const bool playing = battle.view && battle.view->playback.has_value();
    const bool tacticalActive = battle.Active() || battle.view;
    const bool dialog = scene.npcDialog.type >= 0;
    const int focus = session.UiFrame().extension.focusedWindow;
    const bool focused = VisibleWindow(ui::WindowRuntime_FindInstance(session, focus), session);
    const char* phase = "loading";
    bool canAct = false;
    if (session.Disconnected()) phase = "disconnected";
    else if (tacticalActive) {
        if (battle.ending) phase = "battle_ending";
        else if (playing) phase = "animation";
        else if (tactical::CommandFrameReady(session)) { phase = "player_turn"; canAct = true; }
        else if (battle.submitted) phase = "awaiting_result";
        else if (battle.latest && battle.latest->active >= 0) {
            const auto* unit = tactical::FindUnit(*battle.latest, battle.latest->active);
            phase = unit && unit->enemy ? "enemy_turn" : "battle_wait";
        } else phase = "battle_wait";
    } else if (scene.sceneType == 10 || scene.battle.entryPending) phase = "battle_transition";
    else if (CharacterSelectReady(session)) phase = "character_select";
    else if (!Connected(session)) phase = "login";
    else if (WorldReady(session) && !scene.map.waitingForRectangleData) {
        if (dialog) {
            canAct = LiveDialog(session) && ReplySupported(session);
            phase = canAct ? "dialogue" : "window_pending";
        } else if (move.transitionRequestPending || move.directionalTransitionPending) phase = "transition";
        else if (move.pathRebuildPending || move.pathCount || move.pendingDirectionCount ||
            scene.map.movementStepXBits || scene.map.movementStepYBits) phase = "moving";
        else if (focused) phase = "window";
        else { phase = "field"; canAct = true; }
    }
    result["phase"] = String(phase);
    result["playtest_binding"] = PlaytestBinding(session);
    result["checked_step"] = Boolean(true);
    result["checked_hospital"] = Boolean(true);
    result["checked_equipment"] = Boolean(true);
    if(OptionalBool(arguments["arcane"]) && WorldReady(session) && !tacticalActive && scene.sceneType==9)
        result["arcane"]=ArcaneStatus(session);
    result["checked_route"] = Boolean(true);
    result["checked_navigation"] = Boolean(true);
    result["checked_private_frame"] = Boolean(true);
    result["window_kind"] = String(!focused ? "none" : focus==ui::WindowId_TimerNotice ? "timed_notice" : dialog ? "dialogue" : "other");
    result["can_act"] = Boolean(canAct);
    result["scene"] = Scene(scene);
    result["focused_window"] = Integer(focused ? focus : -1);
    result["character"] = CharacterStatus(session);
    result["map"] = MapStatus(session);
    result["dialogue"] = Dialogue(session);
    result["battle"] = Battle(session);
    result["shop"] = ShopObservation(session);
    if (std::string_view(phase) == "field") {
        auto neighbors = Array();
        const int px = scene.map.crypt->playerX.Peek(), py = scene.map.crypt->playerY.Peek();
        for (int dy = -1; dy <= 1; ++dy) for (int dx = -1; dx <= 1; ++dx) {
            if (!dx && !dy) continue;
            auto cell = Object();
            cell["x"] = Integer(px + dx);
            cell["y"] = Integer(py + dy);
            const auto check = world::detail::CheckFieldStep(session, px + dx, py + dy);
            const bool allowed = check == world::detail::FieldRequestResult::Applied;
            cell["available"] = Boolean(allowed);
            if (!allowed) cell["reason"] = FieldResult(check)["error"]["code"];
            neighbors.push_back(cell);
        }
        result["neighbors"] = neighbors;
    }
    if (OptionalBool(arguments["inventory"])) result["inventory"] = Inventory(session);
    return result;
}

Node Ui(session::ClientSession& session)
{
    auto result = Success();
    result["scene"] = Scene(session.WorldScene());
    auto resolution = Object();
    resolution["width"] = Integer(platform::gWindowWidth);
    resolution["height"] = Integer(platform::gWindowHeight);
    result["resolution"] = resolution;
    result["input_width"] = Integer(platform::gWindowWidth);
    result["input_height"] = Integer(platform::gWindowHeight);
    if (const auto notice = character_select::CharacterEntryNotice(session.Connection()); !notice.empty()) {
        auto prompt = Object();
        prompt["ready"] = Boolean(character_select::CharacterEntryNoticeReady(session.Connection()));
        auto lines = Array();
        for (const auto line : notice) lines.push_back(Wide(line));
        prompt["lines"] = lines;
        result["usage_notice"] = prompt;
    }
    const auto& frame = session.UiFrame();
    const int focusedId = frame.extension.focusedWindow;
    const auto* focusedWindow = ui::WindowRuntime_FindInstance(session, focusedId);
    result["focused_window"] = Integer(VisibleWindow(focusedWindow, session) ? focusedId : -1);
    auto windows = Array();
    for (const auto* window : frame.native.windows) {
        if (VisibleWindow(window, session)) windows.push_back(WindowRect(*window, session));
    }
    for (const auto& extended : frame.extension.windows) {
        if (extended && VisibleWindow(&extended->window, session)) {
            windows.push_back(WindowRect(extended->window, session));
        }
    }
    result["windows"] = windows;

    const auto& battle = session.Tactical();
    result["tactical"] = Null();
    if (battle.view) {
        const auto& view = *battle.view;
        auto tacticalUi = Object();
        tacticalUi["control"] = TacticalControlProjection(tactical::ResolveControl(session));
        if (battle.latest) {
            tacticalUi["lease"] = Identity(battle.latest->lease);
            tacticalUi["wave"] = Identity(battle.latest->wave);
            tacticalUi["sequence"] = Identity(battle.latest->sequence);
            tacticalUi["actor"] = Integer(battle.latest->active);
        }
        auto viewport = Object();
        viewport["x"] = Integer(0);
        viewport["y"] = Integer(0);
        viewport["width"] = Integer(view.viewportWidth);
        viewport["height"] = Integer(view.viewportHeight);
        tacticalUi["viewport"] = viewport;
        tacticalUi["visual_wave"] = Identity(view.visual.wave);
        tacticalUi["visual_sequence"] = Identity(view.visual.sequence);
        tacticalUi["visual_revision"] = Identity(view.visual.revision);
        tacticalUi["stage"] = Integer(static_cast<int>(view.stage));
        tacticalUi["playing_animation"] = Boolean(view.playback.has_value());
        tacticalUi["camera"] = Point(view.camera);
        tacticalUi["camera_goal"] = Point(view.cameraGoal);
        tacticalUi["zoom"] = Number(view.zoom);
        tacticalUi["zoom_goal"] = Number(view.zoomGoal);
        tacticalUi["manual_camera"] = Boolean(view.manual);
        tacticalUi["zoom_locked"] = Boolean(view.lockedZoom.has_value());
        tacticalUi["targeting"] = Boolean(view.targeting);
        tacticalUi["party_top"] = Integer(tactical::TacticalPartyTop());
        const auto screenRect = [](const tactical::ControlBounds& box) {
            auto value = Object();
            value["x"] = Integer(box.left);
            value["y"] = Integer(box.top);
            value["width"] = Integer(box.right - box.left);
            value["height"] = Integer(box.bottom - box.top);
            return value;
        };
        auto sprites = Array();
        for (const auto& unit : view.visual.units) {
            const auto bounds = tactical::BattleUnitSpriteBounds(session, unit);
            if (bounds.right <= bounds.left || bounds.bottom <= bounds.top) continue;
            auto sprite = screenRect(bounds);
            sprite["id"] = Integer(unit.id);
            sprite["enemy"] = Boolean(unit.enemy);
            sprites.push_back(sprite);
        }
        tacticalUi["unit_sprites"] = sprites;
        tacticalUi["status_card"] = Null();
        if (battle.controls) {
            const auto& controls = *battle.controls;
            if (controls.statusPlacement.right > controls.statusPlacement.left &&
                controls.statusPlacement.bottom > controls.statusPlacement.top) {
                auto card = screenRect(controls.statusPlacement);
                card["unit"] = Integer(controls.statusUnit);
                card["subject"] = screenRect(controls.statusSubject);
                tacticalUi["status_card"] = card;
            }
            auto menus = Object();
            menus["ready"] = Boolean(tactical::CommandFrameReady(session));
            menus["commands"] = Boolean(controls.commands);
            menus["commands_collapsed"] = Boolean(controls.commandsCollapsed);
            menus["command_toggle_visible"] = Boolean(controls.ShowCommandToggle() && tactical::CommandFrameReady(session));
            menus["skills"] = Boolean(controls.skills);
    menus["skillCategory"] = String(controls.skillMenu == tactical::SkillMenu::Magic ? "magic" : "crafts");
            menus["mercenary_tactics_open"] = Boolean(tactical::MercenaryTacticsOpen(controls));
            if (controls.mercenaryAuto) {
                const auto bounds = tactical::MercenaryTacticsBounds();
                auto editor = Object();
                editor["x"] = Integer(bounds.left);
                editor["y"] = Integer(bounds.top);
                editor["width"] = Integer(bounds.right - bounds.left);
                editor["height"] = Integer(bounds.bottom - bounds.top);
                menus["mercenary_tactics"] = editor;
            }
    menus["magicSchool"] = Integer(controls.magicSchool);
            menus["skill_group"] = Integer(controls.skillGroup);
            menus["option"] = controls.optionMenu ? String(KindName(*controls.optionMenu)) : Null();
            menus["selected"] = controls.selection ? String(KindName(controls.selection->kind)) : Null();
            menus["timeline_bottom"] = Integer(controls.timeline.bottom);
            menus["timeline_scroll"] = Integer(controls.timelineScroll);
            menus["timeline"] = Null();
            if (controls.timeline.right > controls.timeline.left) {
                auto timeline = screenRect(controls.timeline);
                timeline["detail"] = controls.timelineDetail.right > controls.timelineDetail.left
                    ? screenRect(controls.timelineDetail) : Null();
                timeline["focused"] = Integer(controls.gamepadTimelineRow);
                auto nodes = Array();
                for (const auto& node : controls.timelineNodes) {
                    if (node.ordinal < 0) continue;
                    auto target = screenRect(node.bounds);
                    target["id"] = Integer(node.unit);
                    target["ordinal"] = Integer(node.ordinal);
                    target["bonus"] = Wide(tactical::AtBonusLabel(node.bonus));
                    nodes.push_back(target);
                }
                timeline["visibleNodes"] = nodes;
                menus["timeline"] = timeline;
            }
            menus["timer_seconds"] = Integer(controls.timerSecond);
            tacticalUi["controls"] = menus;
        }
        result["tactical"] = tacticalUi;
    }
    return result;
}

FrameCaptureOptions CaptureOptions(const Node& arguments)
{
    Keys(arguments, {"scope", "region"});
    FrameCaptureOptions options;
    if (const auto scope = arguments["scope"]) {
        if (Text(scope) == "window") options.scope = FrameCaptureScope::window;
        else if (Text(scope) != "game") throw InvalidArgument{};
    }
    if (const auto region = arguments["region"]) {
        Keys(region, {"x", "y", "width", "height"});
        options.region = FrameCaptureRectangle{Int(region["x"], 0, 16383), Int(region["y"], 0, 16383),
            Int(region["width"], 1, 16384), Int(region["height"], 1, 16384)};
    }
    return options;
}

Node CaptureFrame(const Node& arguments, const bool currentFrameReady)
{
    const auto options = CaptureOptions(arguments);
    auto frame = currentFrameReady ? CaptureGameFrame(options) : FrameCaptureResult{};
    if (frame.status == FrameCaptureStatus::unavailable) {
        return Failure("FRAME_UNAVAILABLE", "当前会话本轮没有可读取的完整游戏帧。");
    }
    if (frame.status == FrameCaptureStatus::encodingFailed) {
        return Failure("FRAME_ENCODING_FAILED", "无法在内存中编码游戏画面的 PNG 图像。");
    }
    if (frame.status == FrameCaptureStatus::tooLarge) {
        return Failure("FRAME_TOO_LARGE", "PNG 超出管道响应大小限制。可指定 region 截取较小区域。");
    }
    if (frame.status == FrameCaptureStatus::invalidRegion) {
        return Failure("FRAME_REGION_OUT_OF_BOUNDS", "截图区域超出原始画面边界。");
    }

    auto result = Success();
    result["mime_type"] = String("image/png");
    result["image_base64"] = String(std::move(frame.imageBase64));
    result["width"] = Integer(frame.width);
    result["height"] = Integer(frame.height);
    result["scope"] = String(options.scope == FrameCaptureScope::window ? "window" : "game");
    result["source_width"] = Integer(frame.sourceWidth);
    result["source_height"] = Integer(frame.sourceHeight);
    result["origin_x"] = Integer(options.region ? options.region->x : 0);
    result["origin_y"] = Integer(options.region ? options.region->y : 0);
    auto viewport = Object();
    viewport["x"] = Integer(frame.gameViewport.x);
    viewport["y"] = Integer(frame.gameViewport.y);
    viewport["width"] = Integer(frame.gameViewport.width);
    viewport["height"] = Integer(frame.gameViewport.height);
    result["game_viewport"] = viewport;
    return result;
}

Node Logout(session::ClientSession& session)
{
    auto& scene = session.WorldScene();
    if (!Connected(session) || scene.pendingSceneType >= 0 || scene.gameplayRepliesSuppressed != 0
        || scene.logoutToTownPending != 0 || !scene.map.crypt
        || (!WorldReady(session) && (scene.sceneType != 10 || scene.sceneState == 7 || scene.sceneState == 9))) {
        return Failure("SCENE_UNAVAILABLE", "当前场景无法发起原登出流程。");
    }
    if (scene.sceneType == 10) {
        scene.sceneState = 9;
    } else {
        scene.map.crypt->sceneTransitionValue = std::int32_t{0};
        world::SetPendingSceneType(session, 7);
    }
    return Success("queued");
}

Node CloseClient(session::ClientSession& session)
{
    auto& host = session::GetClientHost();
    if (host.CurrentSession() != &session) {
        return Failure("SESSION_NOT_CURRENT", "关闭客户端需要当前会话。");
    }
    for (auto& entry : host.Sessions()) {
        if (!entry.initialized) continue;
        if (!CanCloseSession(entry.session)) {
            return Failure("CLIENT_BUSY", "至少一个会话尚未退出角色或仍在处理请求。请先正常登出。");
        }
    }

    const auto window = reinterpret_cast<HWND>(platform::gLegacyWindow);
    if (!window || !::PostMessageW(window, WM_CLOSE, 0, 0)) {
        return Failure("CLIENT_CLOSE_UNAVAILABLE", "原客户端关闭请求未能排入消息队列。");
    }
    auto result = Success("queued");
    result["next_step"] = String("wait_for_client_exit");
    return result;
}

} // namespace

bool CanCloseSession(session::ClientSession& session)
{
    const auto& scene = session.WorldScene();
    const auto& request = session.Connection().LoginRequests();
    const bool loginScene = scene.sceneType == 1 || (scene.sceneType == 2 && scene.sceneState == 1);
    return loginScene && scene.pendingSceneType < 0 && request.status == 0
        && (!request.autoLoginPending || request.autoLoginCharacterSlot < 0)
        && (!scene.player || !scene.player->action) && scene.worldEntryRepliesPendingMask == 0
        && scene.logoutToTownPending == 0 && scene.battle.entryPending == 0
        && !session.Tactical().Active() && !session.Tactical().view;
}

bool IsUiInputMethod(const std::string_view method) noexcept
{
    return method == "ui.mouse" || method == "ui.key" || method == "ui.text";
}

namespace {

std::uint8_t VirtualKey(std::string_view key)
{
    static constexpr std::pair<std::string_view, std::uint8_t> names[] = {
        {"ArrowLeft", VK_LEFT}, {"ArrowRight", VK_RIGHT}, {"ArrowUp", VK_UP}, {"ArrowDown", VK_DOWN},
        {"Left", VK_LEFT}, {"Right", VK_RIGHT}, {"Up", VK_UP}, {"Down", VK_DOWN},
        {"Enter", VK_RETURN}, {"Escape", VK_ESCAPE}, {"Tab", VK_TAB}, {"Backspace", VK_BACK},
        {"Delete", VK_DELETE}, {"Insert", VK_INSERT}, {"Home", VK_HOME}, {"End", VK_END},
        {"PageUp", VK_PRIOR}, {"PageDown", VK_NEXT}, {"Space", VK_SPACE},
        {"NumpadAdd", VK_ADD}, {"NumpadSubtract", VK_SUBTRACT}, {"NumpadMultiply", VK_MULTIPLY},
        {"NumpadDivide", VK_DIVIDE}, {"NumpadDecimal", VK_DECIMAL},
        {";", VK_OEM_1}, {"=", VK_OEM_PLUS}, {",", VK_OEM_COMMA}, {"-", VK_OEM_MINUS},
        {".", VK_OEM_PERIOD}, {"/", VK_OEM_2}, {"`", VK_OEM_3}, {"[", VK_OEM_4},
        {"\\", VK_OEM_5}, {"]", VK_OEM_6}, {"'", VK_OEM_7}, {" ", VK_SPACE},
    };
    if (key.size() == 1) {
        const char unit = key.front();
        if ((unit >= 'A' && unit <= 'Z') || (unit >= '0' && unit <= '9')) return static_cast<std::uint8_t>(unit);
        if (unit >= 'a' && unit <= 'z') return static_cast<std::uint8_t>(unit - 'a' + 'A');
    }
    if (key.starts_with("F") && key.size() >= 2 && key.size() <= 3) {
        key.remove_prefix(1);
        int number = 0;
        const auto parsed = std::from_chars(key.data(), key.data() + key.size(), number);
        if (parsed.ec == std::errc{} && parsed.ptr == key.data() + key.size() && number >= 1 && number <= 12)
            return static_cast<std::uint8_t>(VK_F1 + number - 1);
        throw InvalidArgument{};
    }
    if (key.starts_with("Numpad") && key.size() == 7 && key.back() >= '0' && key.back() <= '9')
        return static_cast<std::uint8_t>(VK_NUMPAD0 + key.back() - '0');
    for (const auto& [name, code] : names) if (key == name) return code;
    throw InvalidArgument{};
}

void ReadModifiers(const Node& modifiers, UiInput& input)
{
    if (!modifiers) return;
    if (!modifiers.IsSequence() || modifiers.size() > input.modifiers.size()) throw InvalidArgument{};
    for (std::size_t i = 0; i < modifiers.size(); ++i) {
        const auto name = Text(modifiers[i]);
        const auto key = name == "ctrl" ? VK_CONTROL : name == "shift" ? VK_SHIFT : name == "alt" ? VK_MENU : 0;
        if (key == 0 || std::ranges::find(input.modifiers, key) != input.modifiers.end()) throw InvalidArgument{};
        input.modifiers[i] = static_cast<std::uint8_t>(key);
    }
}

void ReadMouseInput(const Node& arguments, UiInput& input)
{
    const auto action = Text(arguments["action"]);
    if (action == "move") {
        Keys(arguments, {"action", "x", "y", "modifiers"});
    } else if (action == "scroll") {
        Keys(arguments, {"action", "x", "y", "delta", "modifiers"});
        input.action = UiInputAction::scroll;
        input.wheelDelta = Int(arguments["delta"], -10, 10) * WHEEL_DELTA;
        if (input.wheelDelta == 0) throw InvalidArgument{};
    } else if (action == "drag") {
        Keys(arguments, {"action", "x", "y", "end_x", "end_y", "button", "modifiers"});
        input.action = UiInputAction::drag;
        input.endX = Int(arguments["end_x"], 0, std::min(16383, platform::gWindowWidth - 1));
        input.endY = Int(arguments["end_y"], 0, std::min(16383, platform::gWindowHeight - 1));
    } else if (action == "click" || action == "double_click") {
        Keys(arguments, {"action", "x", "y", "button", "modifiers"});
        input.action = action == "click" ? UiInputAction::click : UiInputAction::doubleClick;
    } else {
        throw InvalidArgument{};
    }
    input.x = Int(arguments["x"], 0, std::min(16383, platform::gWindowWidth - 1));
    input.y = Int(arguments["y"], 0, std::min(16383, platform::gWindowHeight - 1));
    if (const auto button = arguments["button"]) {
        if (Text(button) == "right") input.button = platform::AutomationMouseButton::right;
        else if (Text(button) != "left") throw InvalidArgument{};
    }
    ReadModifiers(arguments["modifiers"], input);
}

} // namespace

Node PrepareUiInput(const std::string_view method, const Node& arguments, UiInput& input)
{
    try {
        if (method == "ui.mouse") {
            ReadMouseInput(arguments, input);
        } else if (method == "ui.key") {
            Keys(arguments, {"key", "modifiers", "hold_frames"});
            input.action = UiInputAction::key;
            input.key = VirtualKey(Text(arguments["key"]));
            input.holdFrames = OptionalInt(arguments["hold_frames"], 1, 1, 60);
            ReadModifiers(arguments["modifiers"], input);
        } else {
            Keys(arguments, {"text"});
            input.action = UiInputAction::text;
            const auto value = Text(arguments["text"]);
            if (value.empty() || value.size() > 4096 || std::ranges::any_of(value,
                [](const unsigned char unit) { return unit < 0x20 || unit == 0x7f; })) throw InvalidArgument{};
            input.text = text::FromUtf8Wide(value);
            // UTF-8 continuation bytes do not start another Unicode code point.
            if (std::ranges::count_if(value, [](const unsigned char unit) { return (unit & 0xc0) != 0x80; }) > 1024)
                throw InvalidArgument{};
        }
        return Success("queued");
    } catch (const InvalidArgument&) {
        return Failure("INVALID_ARGUMENT", "输入动作、按键或坐标超出当前客户端范围。");
    } catch (const std::system_error&) {
        return Failure("INVALID_ARGUMENT", "输入文本无法解码为 Unicode。");
    }
}

YAML::Node ExecuteGameAutomation(session::ClientSession& session, std::string_view method,
    const YAML::Node& arguments, const bool currentFrameReady)
{
    try {
        // 玩家桥只允许绑定角色的稳定野外中心区域。界面、气泡或其他玩家出现即拒绝。
        if (method == CaptureFrameMethod && arguments["playtest_binding"]) {
            Keys(arguments,{"playtest_binding","expected_floor","expected_x","expected_y"});
            const auto binding=PlaytestBinding(session);
            const auto expected=arguments["playtest_binding"];
            if (!binding.IsMap() || !expected.IsMap() || binding.size()!=expected.size())
                return Failure("STALE_PLAYTEST_ROLE","角色或连接已变化");
            for (const auto& pair:binding) {
                const auto value=expected[pair.first.Scalar()];
                if (!value || !value.IsScalar() || value.Tag()!=pair.second.Tag() || value.Scalar()!=pair.second.Scalar())
                    return Failure("STALE_PLAYTEST_ROLE","角色或线路已变化");
            }
            const int w=platform::gWindowWidth,h=platform::gWindowHeight;
            const auto& scene=session.WorldScene();
            if (!ActionFieldReady(session) || !MatchesFieldOrigin(session,arguments) || w<800 || h<600 ||
                !scene.objects || (world::ReadPlayerFlags18A(session)&0x2000u))
                return Failure("PRIVATE_FRAME_UNAVAILABLE","非稳定野外或存在气泡");
            const int limit=std::clamp(scene.objectUpperBound,0,static_cast<int>(scene.objects->size()));
            for(int i=0;i<limit;++i) {
                const auto& actor=(*scene.objects)[i];
                if (!actor.used || !actor.action) continue;
                if ((actor.flags42 & 0x2000u) || ((actor.category&8u) && actor.action!=scene.player->action))
                    return Failure("PRIVATE_FRAME_UNAVAILABLE","附近存在玩家或气泡");
            }
            const int x=w/4,y=h/4,width=w/2,height=h/2;
            const auto uiState=Ui(session);
            for (const auto& rect:uiState["windows"]) {
                const int id=rect["id"].as<int>(), l=rect["x"].as<int>(), t=rect["y"].as<int>();
                const int r=l+rect["width"].as<int>(),bottom=t+rect["height"].as<int>();
                if ((id!=35 && id!=4 && id!=1 && id!=6 && id!=80001 && id!=66666666) ||
                    (id==35 && (t<y+height+96 || rect["height"].as<int>()>32)) ||
                    (r>x && l<x+width && bottom>y && t<y+height))
                    return Failure("PRIVATE_FRAME_UNAVAILABLE","存在窗口遮挡");
            }
            auto crop=Object(),region=Object();
            region["x"]=Integer(x); region["y"]=Integer(y);
            region["width"]=Integer(width); region["height"]=Integer(height);
            crop["scope"]=String("game"); crop["region"]=region;
            return CaptureFrame(crop,currentFrameReady);
        }
        if (method == CaptureFrameMethod) {
            return CaptureFrame(arguments, currentFrameReady);
        }

        using Handler = Node (*)(session::ClientSession&);
        static constexpr std::array observations{
            std::pair<std::string_view, Handler>{"session.state", SessionState},
            std::pair<std::string_view, Handler>{"character.creation_options", CreationOptions},
            std::pair<std::string_view, Handler>{"dialogue.get", Dialogue},
            std::pair<std::string_view, Handler>{"inventory.get", Inventory},
            std::pair<std::string_view, Handler>{"battle.get", Battle},
            std::pair<std::string_view, Handler>{"ui.get", Ui},
            std::pair<std::string_view, Handler>{"shop.get", ShopObservation},
        };
        for (const auto& [name, handler] : observations) {
            if (method == name) {
                Keys(arguments, {});
                return handler(session);
            }
        }

        const auto connectionScope = session.Connection().CaptureSession();
        if (method == "playtest.snapshot") return PlaytestSnapshot(session, arguments);
        if (method == "session.login") return Login(session, arguments);
        if (method == "character.select") return PickCharacter(session, arguments, false);
        if (method == "character.confirm_entry") return ConfirmEntry(session, arguments);
        if (method == "character.confirm_failure") return ConfirmEntryFailure(session, arguments);
        if (method == "character.begin_create") return PickCharacter(session, arguments, true);
        if (method == "character.create") return CreateCharacter(session, arguments);
        if ((method == "field.move" || method == "field.turn" || method == "dialogue.reply" ||
            method == "field.route" || method == "inventory.equip" || method == "arcane.apply" ||
            method == "battle.preview" || method == "battle.action") && arguments["playtest_binding"]) {
            const auto expected = arguments["playtest_binding"];
            Keys(expected, {"endpoint", "line", "registration", "slot", "connection", "entry", "account_tag"});
            const auto current = PlaytestBinding(session);
            if (!current.IsMap()) return Failure("STALE_PLAYTEST_ROLE", "角色或连接已经失效");
            for (const auto& field : current) {
                const auto value = expected[field.first.Scalar()];
                if (!value || !value.IsScalar() || value.Tag() != field.second.Tag() ||
                    value.Scalar() != field.second.Scalar())
                    return Failure("STALE_PLAYTEST_ROLE", "角色或线路已经变化");
            }
            auto body = YAML::Clone(arguments);
            body.remove("playtest_binding");
            if (method == "arcane.apply") return ArcaneAction(session,body);
            if (method == "field.route") return WalkRoute(session, body);
            if (method == "inventory.equip") return EquipItem(session, body);
            if (method == "field.move") return Move(session, body);
            if (method == "field.turn") return Turn(session, body);
            if (method == "dialogue.reply") return ReplyDialogue(session, body);
            return BattleAction(session, body, method == "battle.preview");
        }
        if (method == "field.move") return Move(session, arguments);
        if (method == "field.turn") return Turn(session, arguments);
        if (method == "dialogue.reply") return ReplyDialogue(session, arguments);
        if (method == "battle.preview") return BattleAction(session, arguments, true);
        if (method == "battle.action") return BattleAction(session, arguments);
        if (method == "battle.ui") return BattleUi(session, arguments);
        if (method == "session.confirm_disconnect") {
            Keys(arguments, {});
            if (!world::ConfirmDisconnectNotice(session))
                return Failure("DISCONNECT_NOTICE_UNAVAILABLE", "当前会话没有已就绪的断线确认提示。");
            return Success("applied");
        }
        if (method == "session.logout") {
            Keys(arguments, {});
            return Logout(session);
        }
        if (method == "client.close") {
            Keys(arguments, {});
            return CloseClient(session);
        }
        return Failure("UNKNOWN_METHOD", "客户端没有此游戏方法。");
    } catch (const InvalidArgument&) {
        return Failure("INVALID_ARGUMENT", "参数缺失、类型不符或超出游戏入口允许范围。");
    } catch (const std::exception&) {
        // 编码和游戏回调的异常诊断不能带入请求正文或凭据。
        return Failure("GAME_ERROR", "客户端处理游戏操作时发生异常。");
    }
}

} // namespace cg::automation
