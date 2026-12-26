#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0602
#endif

#include "cg/automation/ClientAutomation.hpp"
#include "cg/automation/AutomationJson.hpp"
#include "cg/automation/FrameCapture.hpp"
#include "cg/automation/GameAutomation.hpp"
#include "cg/platform/LegacyMouse.hpp"
#include "cg/platform/MainLoop.hpp"
#include "cg/session/ClientHost.hpp"
#include "../platform/MainLoopDependencies.hpp"
#include "../platform/SessionWindow.hpp"

#include <Windows.h>
#include <bcrypt.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <deque>
#include <limits>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cg::automation {
namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

constexpr std::size_t MaxRequestBytes = 64 * 1024;
constexpr std::size_t MaxCachedBytes = 32 * 1024 * 1024;
constexpr std::size_t MaxCachedResponses = 256;
constexpr std::size_t MaxBridgeIdentities = 32;
constexpr std::size_t MaxPending = 8;
constexpr std::size_t MaxJsonDepth = 48;
constexpr std::size_t MaxJsonCollection = 4096;
constexpr std::uint64_t MaxJsonSafeInteger = 9007199254740991;

struct InvalidJson {};
struct ResponseTooLarge {};

bool Digit(char value) noexcept { return value >= '0' && value <= '9'; }

int HexDigit(char value) noexcept
{
    if (Digit(value)) return value - '0';
    if (value >= 'a' && value <= 'f') return value - 'a' + 10;
    if (value >= 'A' && value <= 'F') return value - 'A' + 10;
    return -1;
}

bool ValidUtf8(std::string_view bytes) noexcept
{
    if (bytes.empty()) return true;
    if (bytes.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) return false;
    return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
        bytes.data(), static_cast<int>(bytes.size()), nullptr, 0) != 0;
}

// 同时服务于输入与显式数值类型的回包。匹配 JSON 数值开头并返回所消费的长度。
std::size_t JsonNumberLength(std::string_view source)
{
    std::size_t at = 0;
    const auto peek = [&]() { return at == source.size() ? '\0' : source[at]; };
    if (peek() == '-') ++at;
    if (!Digit(peek())) return 0;
    if (peek() == '0') {
        ++at;
    } else {
        while (Digit(peek())) ++at;
    }
    if (peek() == '.') {
        ++at;
        if (!Digit(peek())) return 0;
        while (Digit(peek())) ++at;
    }
    if (peek() == 'e' || peek() == 'E') {
        ++at;
        if (peek() == '-' || peek() == '+') ++at;
        if (!Digit(peek())) return 0;
        while (Digit(peek())) ++at;
    }
    return at;
}

void AppendCodePoint(std::string& value, std::uint32_t codePoint)
{
    if (codePoint < 0x80u) {
        value.push_back(static_cast<char>(codePoint));
    } else if (codePoint < 0x800u) {
        value.push_back(static_cast<char>(0xC0u | (codePoint >> 6)));
        value.push_back(static_cast<char>(0x80u | (codePoint & 0x3Fu)));
    } else if (codePoint < 0x10000u) {
        value.push_back(static_cast<char>(0xE0u | (codePoint >> 12)));
        value.push_back(static_cast<char>(0x80u | ((codePoint >> 6) & 0x3Fu)));
        value.push_back(static_cast<char>(0x80u | (codePoint & 0x3Fu)));
    } else {
        value.push_back(static_cast<char>(0xF0u | (codePoint >> 18)));
        value.push_back(static_cast<char>(0x80u | ((codePoint >> 12) & 0x3Fu)));
        value.push_back(static_cast<char>(0x80u | ((codePoint >> 6) & 0x3Fu)));
        value.push_back(static_cast<char>(0x80u | (codePoint & 0x3Fu)));
    }
}

// 限定 JSON 词法，并在构造 Node 时保留标量类型。拒绝别名、重复键及过深结构。
class JsonReader final {
public:
    explicit JsonReader(std::string_view source) : source_(source) {}

    YAML::Node Read()
    {
        if (!ValidUtf8(source_)) throw InvalidJson {};
        auto value = ReadValue(0);
        SkipSpaces();
        if (at_ != source_.size()) throw InvalidJson {};
        return value;
    }

private:
    char Peek() const { return at_ == source_.size() ? '\0' : source_[at_]; }

    char Take()
    {
        if (at_ == source_.size()) throw InvalidJson {};
        return source_[at_++];
    }

    void SkipSpaces()
    {
        while (Peek() == ' ' || Peek() == '\t' || Peek() == '\r' || Peek() == '\n') ++at_;
    }

    bool Consume(char value)
    {
        SkipSpaces();
        if (Peek() != value) return false;
        ++at_;
        return true;
    }

    void Expect(char value)
    {
        if (!Consume(value)) throw InvalidJson {};
    }

    void ExpectLiteral(std::string_view text)
    {
        if (!source_.substr(at_).starts_with(text)) throw InvalidJson {};
        at_ += text.size();
    }

    std::uint32_t ReadCodeUnit()
    {
        std::uint32_t unit = 0;
        for (int index = 0; index < 4; ++index) {
            const auto digit = HexDigit(Take());
            if (digit < 0) throw InvalidJson {};
            unit = unit * 16u + static_cast<std::uint32_t>(digit);
        }
        return unit;
    }

    void ReadUnicode(std::string& text)
    {
        auto codePoint = ReadCodeUnit();
        if (codePoint >= 0xD800u && codePoint <= 0xDBFFu) {
            ExpectLiteral("\\u");
            const auto low = ReadCodeUnit();
            if (low < 0xDC00u || low > 0xDFFFu) throw InvalidJson {};
            codePoint = 0x10000u + ((codePoint - 0xD800u) << 10) + low - 0xDC00u;
        } else if (codePoint >= 0xDC00u && codePoint <= 0xDFFFu) {
            throw InvalidJson {};
        }
        AppendCodePoint(text, codePoint);
    }

    std::string ReadString()
    {
        Expect('"');
        std::string text;
        for (;;) {
            const auto value = Take();
            if (value == '"') return text;
            if (static_cast<unsigned char>(value) < 0x20) throw InvalidJson {};
            if (value != '\\') {
                text.push_back(value);
                continue;
            }
            switch (const auto escape = Take()) {
            case '"': case '\\': case '/': text.push_back(escape); break;
            case 'b': text.push_back('\b'); break;
            case 'f': text.push_back('\f'); break;
            case 'n': text.push_back('\n'); break;
            case 'r': text.push_back('\r'); break;
            case 't': text.push_back('\t'); break;
            case 'u': ReadUnicode(text); break;
            default: throw InvalidJson {};
            }
        }
    }

    YAML::Node ReadObject(std::size_t depth)
    {
        Expect('{');
        auto result = json::Object();
        if (Consume('}')) return result;
        std::unordered_set<std::string> keys;
        do {
            auto key = ReadString();
            if (keys.size() == MaxJsonCollection || !keys.insert(key).second) throw InvalidJson {};
            Expect(':');
            result.force_insert(key, ReadValue(depth + 1));
        } while (Consume(','));
        Expect('}');
        return result;
    }

    YAML::Node ReadArray(std::size_t depth)
    {
        Expect('[');
        auto result = json::Array();
        if (Consume(']')) return result;
        do {
            if (result.size() == MaxJsonCollection) throw InvalidJson {};
            result.push_back(ReadValue(depth + 1));
        } while (Consume(','));
        Expect(']');
        return result;
    }

    YAML::Node ReadValue(std::size_t depth)
    {
        if (depth >= MaxJsonDepth) throw InvalidJson {};
        SkipSpaces();
        switch (Peek()) {
        case '{': return ReadObject(depth);
        case '[': return ReadArray(depth);
        case '"': return json::String(ReadString());
        case 't': ExpectLiteral("true"); return json::Boolean(true);
        case 'f': ExpectLiteral("false"); return json::Boolean(false);
        case 'n': ExpectLiteral("null"); return json::Null();
        default: break;
        }
        const auto length = JsonNumberLength(source_.substr(at_));
        if (length == 0) throw InvalidJson {};
        const auto value = source_.substr(at_, length);
        at_ += length;
        return json::TaggedScalar(std::string(value), value.find_first_of(".eE") == value.npos
            ? json::IntegerTag : json::FloatTag);
    }

    std::string_view source_;
    std::size_t at_ = 0;
};

class JsonWriter final {
public:
    std::string WriteFrame(const YAML::Node& value)
    {
        Write(value, 0);
        bytes_.push_back('\n');
        return std::move(bytes_);
    }

private:
    void Append(std::string_view value)
    {
        if (value.size() > MaxResponseBytes - bytes_.size()) throw ResponseTooLarge {};
        bytes_.append(value);
    }

    void Quote(std::string_view value)
    {
        constexpr std::string_view hex = "0123456789abcdef";
        if (!ValidUtf8(value)) throw InvalidJson {};
        Append("\"");
        std::size_t start = 0;
        for (std::size_t at = 0; at < value.size(); ++at) {
            const auto character = static_cast<unsigned char>(value[at]);
            if (character >= 0x20 && character != '"' && character != '\\') continue;
            Append(value.substr(start, at - start));
            if (character == '"') {
                Append("\\\"");
            } else if (character == '\\') {
                Append("\\\\");
            } else {
                const char escape[] {'\\', 'u', '0', '0', hex[character >> 4], hex[character & 0x0F]};
                Append(std::string_view(escape, sizeof(escape)));
            }
            start = at + 1;
        }
        Append(value.substr(start));
        Append("\"");
    }

    void WriteCollection(const YAML::Node& value, std::size_t depth)
    {
        const bool map = value.IsMap();
        Append(map ? "{" : "[");
        bool first = true;
        for (const auto& entry : value) {
            if (!first) Append(",");
            first = false;
            if (map) {
                if (!entry.first.IsScalar()) throw InvalidJson {};
                Quote(entry.first.Scalar());
                Append(":");
                Write(entry.second, depth + 1);
            } else {
                Write(entry, depth + 1);
            }
        }
        Append(map ? "}" : "]");
    }

    void Write(const YAML::Node& value, std::size_t depth)
    {
        if (depth >= MaxJsonDepth) throw ResponseTooLarge {};
        if (value.IsMap() || value.IsSequence()) {
            WriteCollection(value, depth);
            return;
        }
        if (value.IsNull()) {
            Append("null");
            return;
        }
        if (!value.IsScalar()) throw InvalidJson {};
        const auto& raw = value.Scalar();
        const auto& tag = value.Tag();
        if (tag == json::StringTag) {
            Quote(raw);
        } else if (tag == json::BooleanTag && (raw == "true" || raw == "false")) {
            Append(raw);
        } else if (!raw.empty() && JsonNumberLength(raw) == raw.size() &&
            (tag == json::FloatTag || (tag == json::IntegerTag && raw.find_first_of(".eE") == raw.npos))) {
            Append(raw);
        } else {
            throw InvalidJson {};
        }
    }

    std::string bytes_;
};

using Reply = std::shared_ptr<const std::string>;

Reply EncodeReply(const YAML::Node& response)
{
    return std::make_shared<const std::string>(JsonWriter().WriteFrame(response));
}

YAML::Node Response(std::string_view id, std::string_view phase, std::uint64_t sessionId = 0)
{
    auto response = json::Object();
    response["request_id"] = id.empty() ? json::Null() : json::String(std::string(id));
    response["phase"] = json::String(std::string(phase));
    response["session_id"] = sessionId == 0 ? json::Null() : json::Unsigned(sessionId);
    return response;
}

YAML::Node ErrorBody(const char* code, const char* message)
{
    auto error = json::Object();
    error["code"] = json::String(code);
    error["message"] = json::String(message);
    return error;
}

Reply ErrorReply(std::string_view id, const char* code, const char* message, std::uint64_t sessionId = 0)
{
    auto response = Response(id, "completed", sessionId);
    response["error"] = ErrorBody(code, message);
    return EncodeReply(response);
}

constexpr std::string_view ListSessionsMethod = "client.sessions";
constexpr std::string_view CreateSessionMethod = "client.session.create";
constexpr std::string_view SelectSessionMethod = "client.session.select";
constexpr std::string_view CloseSessionMethod = "client.session.close";

bool IsHostSessionMethod(std::string_view method) noexcept
{
    return method == ListSessionsMethod || method == CreateSessionMethod || method == SelectSessionMethod
        || method == CloseSessionMethod;
}

bool ReadsBackgroundSession(std::string_view method) noexcept
{
    return method == "session.state" || method == "battle.get" || method == "inventory.get"
        || method == "character.creation_options";
}

YAML::Node SessionNotCurrent()
{
    auto result = json::Object();
    result["ok"] = json::Boolean(false);
    result["error"] = ErrorBody("SESSION_NOT_CURRENT", "请先切换到目标会话，再执行此操作。");
    return result;
}

std::optional<std::uint64_t> ParseUnsigned(std::string_view raw)
{
    if (raw.empty() || (raw.size() > 1 && raw.front() == '0')) return std::nullopt;
    std::uint64_t number = 0;
    const auto end = raw.data() + raw.size();
    const auto parsed = std::from_chars(raw.data(), end, number);
    if (parsed.ec != std::errc {} || parsed.ptr != end) return std::nullopt;
    return number;
}

std::string_view ReadStringField(const YAML::Node& field)
{
    return field && field.IsScalar() && field.Tag() == json::StringTag
        ? std::string_view(field.Scalar()) : std::string_view {};
}

std::optional<std::uint64_t> ReadIntegerField(const YAML::Node& field)
{
    return field && field.IsScalar() && field.Tag() == json::IntegerTag
        ? ParseUnsigned(field.Scalar()) : std::nullopt;
}

constexpr std::size_t BridgeIdLength = 32;

std::optional<std::uint64_t> ParseRequestId(std::string_view id)
{
    if (id.size() <= BridgeIdLength + 1 || id[BridgeIdLength] != ':') return std::nullopt;
    for (const auto character : id.substr(0, BridgeIdLength)) {
        if (!Digit(character) && (character < 'a' || character > 'f')) return std::nullopt;
    }
    const auto sequence = ParseUnsigned(id.substr(BridgeIdLength + 1));
    if (!sequence || *sequence == 0) return std::nullopt;
    return sequence;
}

// 签发编号保留 ec01 段，旧版桥使用的 UUID v4 在此位置固定以 4 开头。
bool IsBridgeLease(std::string_view id) noexcept
{
    return id.substr(12, 4) == "ec01";
}

bool IsObservation(std::string_view method) noexcept
{
    return method == ListSessionsMethod || ReadsBackgroundSession(method) || method == "playtest.snapshot"
        || method == "dialogue.get" || method == "ui.get" || method == "shop.get";
}

struct Request final {
    std::string id;
    std::string method;
    YAML::Node args;
    Clock::time_point deadline;
    std::uint64_t requestedSession = 0;
    std::uint64_t actualSession = 0;
    bool running = false;
    Reply reply;
};

class Handle final {
public:
    Handle() noexcept = default;
    explicit Handle(HANDLE value) noexcept : value_(value) {}
    ~Handle() { if (value_ && value_ != INVALID_HANDLE_VALUE) CloseHandle(value_); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    [[nodiscard]] HANDLE Get() const noexcept { return value_; }
    void Set(HANDLE value) noexcept { value_ = value; } // 仅创建时写入。

private:
    HANDLE value_ = nullptr;
};

DWORD CreateUserPipe(std::wstring_view name, Handle& pipe)
{
    HANDLE tokenValue = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tokenValue)) return GetLastError();
    const Handle token(tokenValue);
    DWORD bytes = 0;
    if (GetTokenInformation(token.Get(), TokenUser, nullptr, 0, &bytes) ||
        GetLastError() != ERROR_INSUFFICIENT_BUFFER || bytes == 0) return ERROR_INVALID_DATA;
    std::vector<unsigned char> tokenData(bytes);
    if (!GetTokenInformation(token.Get(), TokenUser, tokenData.data(), bytes, &bytes)) return GetLastError();
    const auto sid = reinterpret_cast<const TOKEN_USER*>(tokenData.data())->User.Sid;
    if (!IsValidSid(sid)) return ERROR_INVALID_SID;
    const auto aclBytes = static_cast<DWORD>(sizeof(ACL) + sizeof(ACCESS_ALLOWED_ACE) - sizeof(DWORD))
        + GetLengthSid(sid);
    std::vector<unsigned char> aclData(aclBytes);
    const auto acl = reinterpret_cast<PACL>(aclData.data());
    SECURITY_DESCRIPTOR descriptor {};
    if (!InitializeAcl(acl, aclBytes, ACL_REVISION) ||
        !AddAccessAllowedAce(acl, ACL_REVISION, FILE_GENERIC_READ | FILE_GENERIC_WRITE, sid) ||
        !InitializeSecurityDescriptor(&descriptor, SECURITY_DESCRIPTOR_REVISION) ||
        !SetSecurityDescriptorDacl(&descriptor, TRUE, acl, FALSE)) {
        return GetLastError();
    }
    SECURITY_ATTRIBUTES security {sizeof(SECURITY_ATTRIBUTES), &descriptor, FALSE};
    std::wstring path = L"\\\\.\\pipe\\";
    path += name;
    pipe.Set(CreateNamedPipeW(path.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1,
        64 * 1024, 64 * 1024, 0, &security));
    return pipe.Get() == INVALID_HANDLE_VALUE ? GetLastError() : ERROR_SUCCESS;
}

DWORD RemainingMilliseconds(Clock::time_point deadline)
{
    const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now());
    return remaining.count() > 0 ? static_cast<DWORD>(remaining.count()) : 0;
}

struct RequestLine final {
    std::string bytes;
    ~RequestLine() { SecureZeroMemory(bytes.data(), bytes.size()); }
};

} // namespace

bool ValidPipeName(std::wstring_view name) noexcept
{
    if (name.empty() || name.size() > 64) return false;
    return std::ranges::all_of(name, [](wchar_t character) {
        return (character >= L'A' && character <= L'Z') || (character >= L'a' && character <= L'z')
            || (character >= L'0' && character <= L'9') || character == L'_' || character == L'-';
    });
}

struct ClientAutomation::Impl final {
    struct ActiveInput {
        std::shared_ptr<Request> request;
        UiInput input;
        int frame = 0;
        int lastX = 0;
        int lastY = 0;
        bool mousePressed = false;
        bool keyPressed = false;
        std::array<bool, 3> modifiersPressed{};
        bool finished = false;
        const char* error = nullptr;
        const char* message = nullptr;

        void Fail(const char* code, const char* text) noexcept
        {
            error = code;
            message = text;
            finished = true;
        }

        bool ReleaseButtons() noexcept
        {
            const auto id = request->actualSession;
            const bool released = mousePressed || keyPressed;
            if (mousePressed) {
                platform::ApplyAutomationMouse(id, platform::AutomationMouseAction::release, lastX, lastY, input.button);
                mousePressed = false;
            }
            if (keyPressed) {
                platform::ApplyAutomationKey(id, input.key, false);
                keyPressed = false;
            }
            return released;
        }

        void Release() noexcept
        {
            ReleaseButtons();
            for (std::size_t i = modifiersPressed.size(); i != 0; --i) {
                if (modifiersPressed[i - 1]) platform::ApplyAutomationKey(request->actualSession, input.modifiers[i - 1], false);
            }
            modifiersPressed.fill(false);
        }

        void Begin(session::ClientSession& session)
        {
            const auto id = request->actualSession;
            if (input.action == UiInputAction::text) {
                if (!platform::AppendAutomationText(id, input.text))
                    Fail("TEXT_INPUT_UNAVAILABLE", "当前游戏界面没有已聚焦的输入框。");
                finished = true;
                return;
            }

            const auto keyHeld = [&session](const std::uint8_t key) {
                return key != 0 && (session.UiFrame().keyStates[key] & 2u) != 0;
            };
            const bool takesMouse = input.action != UiInputAction::key;
            if ((takesMouse && platform::ReadSessionMouseHeldButtons(session) != 0) || keyHeld(input.key)
                || std::ranges::any_of(input.modifiers, keyHeld)) {
                Fail("INPUT_BUSY", "当前会话的目标按键或鼠标按钮已按下。");
                return;
            }
            for (std::size_t i = 0; i < input.modifiers.size(); ++i) {
                if (input.modifiers[i] != 0) modifiersPressed[i] = platform::ApplyAutomationKey(id, input.modifiers[i], true);
            }
            if (input.action == UiInputAction::key) {
                keyPressed = platform::ApplyAutomationKey(id, input.key, true);
                if (!keyPressed) Fail("INPUT_UNAVAILABLE", "当前会话无法处理键盘输入。");
                return;
            }

            using MouseAction = platform::AutomationMouseAction;
            auto action = MouseAction::move;
            switch (input.action) {
            case UiInputAction::click:
            case UiInputAction::drag: action = MouseAction::press; break;
            case UiInputAction::doubleClick: action = MouseAction::doubleClick; break;
            case UiInputAction::scroll: action = MouseAction::wheel; break;
            default: break;
            }
            lastX = input.x;
            lastY = input.y;
            if (!platform::ApplyAutomationMouse(id, action, lastX, lastY, input.button, input.wheelDelta)) {
                Fail("INPUT_UNAVAILABLE", "当前会话无法处理鼠标输入。");
                return;
            }
            mousePressed = action == MouseAction::press || action == MouseAction::doubleClick;
        }

        void Apply(session::ClientSession& session)
        {
            constexpr int dragFrames = 6;
            const bool needsHoverFrame = input.action == UiInputAction::click || input.action == UiInputAction::doubleClick
                || input.action == UiInputAction::drag || input.action == UiInputAction::scroll;
            const int actionFrame = frame - static_cast<int>(needsHoverFrame);
            if (actionFrame < 0) {
                // 地图点击使用上一帧的遮挡结果。先移动光标，让窗口在按键前刷新命中。
                if (platform::ReadSessionMouseHeldButtons(session) != 0) {
                    Fail("INPUT_BUSY", "当前会话的目标按键或鼠标按钮已按下。");
                } else if (!platform::ApplyAutomationMouse(request->actualSession, platform::AutomationMouseAction::move,
                    input.x, input.y, input.button)) {
                    Fail("INPUT_UNAVAILABLE", "当前会话无法处理鼠标输入。");
                }
            } else if (actionFrame == 0) {
                Begin(session);
            } else if (input.action == UiInputAction::drag && actionFrame <= dragFrames) {
                lastX = input.x + (input.endX - input.x) * actionFrame / dragFrames;
                lastY = input.y + (input.endY - input.y) * actionFrame / dragFrames;
                if (!platform::ApplyAutomationMouse(request->actualSession, platform::AutomationMouseAction::move,
                        lastX, lastY, input.button)) {
                    Fail("INPUT_UNAVAILABLE", "当前会话无法继续拖动。");
                }
            } else if (input.action != UiInputAction::key || actionFrame >= input.holdFrames) {
                const bool released = ReleaseButtons();
                // Drop handlers may read the modifier on the same frame as the mouse release.
                finished = !released || std::ranges::none_of(modifiersPressed, [](bool pressed) { return pressed; });
            }
            ++frame;
            if (finished) Release();
        }
    };

    Handle pipe_;
    Handle stopEvent_;
    Handle ioEvent_;
    std::thread worker_;
    std::string instanceId_;
    std::mutex mutex_;
    // 旧桥自行选择写身份，不能逐出后重新接受。新版桥只能使用本进程签发的编号。
    std::unordered_map<std::string, std::uint64_t> highWater_;
    struct Lease { std::uint64_t sequence = 0, touched = 0; };
    std::unordered_map<std::string, Lease> leases_;
    std::uint64_t issued_ = 0, submissions_ = 0, queries_ = 0, recycled_ = 0, lastRecycleMs_ = 0;
    const Clock::time_point started_ = Clock::now();
    std::unordered_map<std::string, std::shared_ptr<Request>> requests_;
    std::deque<std::shared_ptr<Request>> pending_;
    std::deque<std::string> completed_;
    std::size_t cachedBytes_ = 0;
    std::shared_ptr<Request> frameRequest_; // 仅主线程持有，跨同一轮的帧头和成帧回调。
    std::optional<ActiveInput> inputRequest_; // 按下、拖动与抬起分帧送入原客户端逻辑。

    DWORD Start(std::wstring_view name)
    {
        stopEvent_.Set(CreateEventW(nullptr, TRUE, FALSE, nullptr));
        if (!stopEvent_.Get()) return GetLastError();
        ioEvent_.Set(CreateEventW(nullptr, TRUE, FALSE, nullptr));
        if (!ioEvent_.Get()) return GetLastError();
        std::array<unsigned char, 16> nonce {};
        if (BCryptGenRandom(nullptr, nonce.data(), static_cast<ULONG>(nonce.size()),
            BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0) return ERROR_GEN_FAILURE;
        constexpr std::string_view hex = "0123456789abcdef";
        for (const auto byte : nonce) {
            instanceId_.push_back(hex[byte >> 4]);
            instanceId_.push_back(hex[byte & 0x0F]);
        }
        const auto result = CreateUserPipe(name, pipe_);
        if (result != ERROR_SUCCESS) return result;
        worker_ = std::thread([this] { Run(); });
        return ERROR_SUCCESS;
    }

    ~Impl()
    {
        if (worker_.joinable()) {
            SetEvent(stopEvent_.Get());
            worker_.join();
        }
    }

    [[nodiscard]] bool Stopped() const noexcept
    {
        return WaitForSingleObject(stopEvent_.Get(), 0) != WAIT_TIMEOUT;
    }

    OVERLAPPED NewOperation()
    {
        ResetEvent(ioEvent_.Get());
        OVERLAPPED operation {};
        operation.hEvent = ioEvent_.Get();
        return operation;
    }

    bool FinishPending(OVERLAPPED& operation, DWORD timeout, DWORD& transferred)
    {
        const HANDLE events[] {stopEvent_.Get(), ioEvent_.Get()};
        const auto outcome = WaitForMultipleObjects(2, events, FALSE, timeout);
        if (outcome == WAIT_OBJECT_0 + 1) {
            return GetOverlappedResult(pipe_.Get(), &operation, &transferred, FALSE) != FALSE;
        }
        // OVERLAPPED 在离开栈前必须结束。只有传输线程发起和回收此处的 IO。
        static_cast<void>(CancelIoEx(pipe_.Get(), &operation));
        static_cast<void>(GetOverlappedResult(pipe_.Get(), &operation, &transferred, TRUE));
        return false;
    }

    bool Connect()
    {
        auto operation = NewOperation();
        if (ConnectNamedPipe(pipe_.Get(), &operation)) return true;
        const auto error = GetLastError();
        DWORD transferred = 0;
        if (error == ERROR_PIPE_CONNECTED) return true;
        return error == ERROR_IO_PENDING && FinishPending(operation, INFINITE, transferred);
    }

    bool Read(char* buffer, DWORD capacity, DWORD timeout, DWORD& transferred)
    {
        auto operation = NewOperation();
        return ReadFile(pipe_.Get(), buffer, capacity, &transferred, &operation) != FALSE ||
            (GetLastError() == ERROR_IO_PENDING && FinishPending(operation, timeout, transferred));
    }

    bool WriteFrame(std::string_view frame)
    {
        const auto deadline = Clock::now() + 5s;
        while (!frame.empty() && !Stopped() && Clock::now() < deadline) {
            auto operation = NewOperation();
            const auto count = static_cast<DWORD>(std::min<std::size_t>(frame.size(), 64 * 1024));
            DWORD transferred = 0;
            if (!WriteFile(pipe_.Get(), frame.data(), count, &transferred, &operation) &&
                (GetLastError() != ERROR_IO_PENDING ||
                    !FinishPending(operation, RemainingMilliseconds(deadline), transferred))) return false;
            if (transferred == 0) return false;
            frame.remove_prefix(transferred);
        }
        return frame.empty();
    }

    enum class ReadResult { Complete, Invalid, Closed };

    ReadResult ReadFrame(RequestLine& line)
    {
        const auto deadline = Clock::now() + 2s;
        std::array<char, 4096> buffer {};
        while (!Stopped() && Clock::now() < deadline) {
            DWORD count = 0;
            if (!Read(buffer.data(), static_cast<DWORD>(buffer.size()),
                RemainingMilliseconds(deadline), count) || count == 0) return ReadResult::Closed;
            const std::string_view part(buffer.data(), count);
            const auto newline = part.find('\n');
            const auto body = part.substr(0, newline);
            const bool tooLong = body.size() > MaxRequestBytes - line.bytes.size();
            const bool trailing = newline != part.npos && newline + 1 != part.size();
            if (!tooLong && !trailing) line.bytes.append(body);
            SecureZeroMemory(buffer.data(), count);
            if (tooLong || trailing) return ReadResult::Invalid;
            if (newline != part.npos) return ReadResult::Complete;
        }
        return ReadResult::Closed;
    }

    void Serve()
    {
        RequestLine line;
        const auto frame = ReadFrame(line);
        if (frame == ReadResult::Closed || Stopped()) return;
        const auto reply = frame == ReadResult::Complete
            ? HandleRequest(line.bytes)
            : ErrorReply({}, "invalid_frame", "管道请求必须是一行且不超过 64 KiB。");
        SecureZeroMemory(line.bytes.data(), line.bytes.size());
        if (!WriteFrame(*reply) || Stopped()) return;
        // DisconnectNamedPipe 会丢弃未读的响应。桥收到 LF 即关闭，最多等待 250 ms。
        char extra = '\0';
        DWORD ignored = 0;
        static_cast<void>(Read(&extra, 1, 250, ignored));
    }

    void Run() noexcept
    {
        while (!Stopped()) {
            if (!Connect()) {
                static_cast<void>(DisconnectNamedPipe(pipe_.Get()));
                if (WaitForSingleObject(stopEvent_.Get(), 10) != WAIT_TIMEOUT) break;
                continue;
            }
            try { Serve(); } catch (...) { /* 仅断开本连接，不回显输入或异常正文。 */ }
            static_cast<void>(DisconnectNamedPipe(pipe_.Get()));
        }
    }

    void ExpireQueued(Clock::time_point now)
    {
        std::erase_if(pending_, [&](const auto& request) {
            if (now < request->deadline) return false;
            requests_.erase(request->id);
            return true;
        });
    }

    Reply StatusLocked(std::string_view id, std::uint64_t sequence)
    {
        if (const auto found = requests_.find(std::string(id)); found != requests_.end()) {
            const auto& request = *found->second;
            if (request.reply) return request.reply;
            return EncodeReply(Response(id, request.running ? "running" : "queued", request.actualSession));
        }
        const std::string identity(id.substr(0, BridgeIdLength));
        const auto bridge = highWater_.find(identity);
        const auto lease = leases_.find(identity);
        const bool expired = IsBridgeLease(id) ? lease == leases_.end() || sequence <= lease->second.sequence
                                               : bridge != highWater_.end() && sequence <= bridge->second;
        return EncodeReply(Response(id, expired ? "expired" : "unknown"));
    }

    void CacheLocked(const std::shared_ptr<Request>& request, Reply reply)
    {
        // 结果历史仅保留回包及身份，提交参数可能含本次认证凭据。
        request->args.reset();
        completed_.push_back(request->id);
        cachedBytes_ += reply->size();
        request->reply = std::move(reply);
        while (completed_.size() > MaxCachedResponses || cachedBytes_ > MaxCachedBytes) {
            const auto found = requests_.find(completed_.front());
            cachedBytes_ -= found->second->reply->size();
            requests_.erase(found);
            completed_.pop_front();
        }
    }

    Reply Submit(std::shared_ptr<Request> request, std::uint64_t sequence)
    {
        auto identity = request->id.substr(0, BridgeIdLength);
        const auto queuedReply = EncodeReply(Response(request->id, "queued"));
        std::lock_guard lock(mutex_);
        ExpireQueued(Clock::now());
        ++submissions_;
        if (requests_.contains(request->id)) return StatusLocked(request->id, sequence);
        std::uint64_t observation = 0;
        auto* water = &observation;
        if (IsBridgeLease(identity)) {
            const auto lease = leases_.find(identity);
            if (lease == leases_.end())
                return ErrorReply(request->id, "bridge_retired", "桥编号已回收。请重开桥核对角色和旧账本，禁止补发。");
            lease->second.touched = submissions_;
            water = &lease->second.sequence;
        } else if (const auto bridge = highWater_.find(identity); bridge != highWater_.end()) {
            water = &bridge->second;
        } else if (!IsObservation(request->method)) {
            if (highWater_.size() >= MaxBridgeIdentities)
                return ErrorReply(request->id, "bridge_limit", "旧桥写身份已满。请更新桥后重新观察，禁止补发。");
            water = &highWater_.emplace(std::move(identity), 0).first->second;
        }
        if (sequence <= *water) return StatusLocked(request->id, sequence);
        if (Clock::now() >= request->deadline) {
            *water = sequence;
            return EncodeReply(Response(request->id, "expired"));
        }
        // 发布高水位前完成登记。断线重连只查询原序号，不会再次主线程派发。
        requests_.emplace(request->id, request);
        try {
            if (pending_.size() == MaxPending) {
                const auto rejected = ErrorReply(request->id, "queue_full", "客户端自动化请求队列已满。");
                CacheLocked(request, rejected);
                *water = sequence;
                return rejected;
            }
            pending_.push_back(request);
        } catch (...) {
            requests_.erase(request->id);
            throw;
        }
        *water = sequence;
        return queuedReply;
    }

    Reply HandleRequest(std::string_view frame)
    {
        YAML::Node request;
        try {
            request = JsonReader(frame).Read();
        } catch (const InvalidJson&) {
            return ErrorReply({}, "invalid_json", "请求需要严格 UTF-8 JSON 对象。");
        }
        if (!request.IsMap()) return ErrorReply({}, "invalid_request", "请求需要 JSON 对象。");
        const YAML::Node& envelope = request;
        const auto id = ReadStringField(envelope["request_id"]);
        const auto sequence = ParseRequestId(id);
        if (!sequence) return ErrorReply({}, "invalid_request_id", "请求 ID 不符合桥身份和十进制序号格式。");
        const auto version = ReadIntegerField(envelope["version"]);
        if (!version || *version != 1) return ErrorReply(id, "invalid_version", "客户端只支持版本 1。");
        const auto method = ReadStringField(envelope["method"]);
        if (method.empty() || method.size() > 64 || method.find('\0') != method.npos) {
            return ErrorReply(id, "invalid_method", "请求缺少有效方法名。");
        }
        if (method == "request.get") {
            if (envelope.size() != 3) return ErrorReply(id, "invalid_request", "状态查询含有多余字段。");
            std::lock_guard lock(mutex_);
            ExpireQueued(Clock::now());
            ++queries_;
            return StatusLocked(id, *sequence);
        }
        const auto sessionField = envelope["session_id"];
        const auto timeoutField = envelope["timeout_ms"];
        const auto sessionId = sessionField ? ReadIntegerField(sessionField) : std::optional<std::uint64_t>(0);
        const auto timeout = timeoutField ? ReadIntegerField(timeoutField) : std::optional<std::uint64_t>(5000);
        const auto deadline = ReadIntegerField(envelope["deadline_unix_ms"]);
        const auto args = envelope["args"];
        const std::size_t expectedFields = 5u + (sessionField ? 1u : 0u) + (timeoutField ? 1u : 0u);
        if (envelope.size() != expectedFields || !args || !args.IsMap() || !sessionId
            || (sessionField && (*sessionId == 0 || *sessionId > MaxJsonSafeInteger))
            || !timeout || *timeout == 0 || *timeout > 30000
            || !deadline || *deadline == 0 || *deadline > MaxJsonSafeInteger) {
            return ErrorReply(id, "invalid_request", "请求字段、会话 ID 或期限超出允许范围。");
        }
        // 绝对期限包含桥侧排队。入队前只做一次 UTC 到 steady 的换算，查询不续期。
        const auto steadyNow = Clock::now();
        const auto wallNow = std::chrono::ceil<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        const auto remaining = std::clamp(static_cast<std::int64_t>(*deadline) - static_cast<std::int64_t>(wallNow),
            std::int64_t {0}, static_cast<std::int64_t>(*timeout));
        auto task = std::make_shared<Request>();
        task->id = id;
        task->method = method;
        task->args = YAML::Clone(args);
        task->deadline = steadyNow + std::chrono::milliseconds(remaining);
        task->requestedSession = *sessionId;
        return Submit(std::move(task), *sequence);
    }

    YAML::Node ListSessions(session::ClientHost& host) const
    {
        auto result = json::Object();
        result["ok"] = json::Boolean(true);
        result["status"] = json::String("observed");
        result["process_id"] = json::Unsigned(GetCurrentProcessId());
        result["instance_id"] = json::String(instanceId_);
        const auto current = host.CurrentId();
        result["current_session_id"] = current == 0 ? json::Null() : json::Unsigned(current);
        auto sessions = json::Array();
        for (auto& item : host.Sessions()) {
            if (!item.initialized) continue;
            auto entry = json::Object();
            entry["session_id"] = json::Unsigned(item.id);
            entry["initialized"] = json::Boolean(item.initialized);
            entry["is_current"] = json::Boolean(item.id == current);
            entry["disconnected"] = json::Boolean(item.session.Disconnected());
            entry["scene_type"] = json::Integer(item.session.WorldScene().sceneType);
            entry["scene_state"] = json::Integer(item.session.WorldScene().sceneState);
            sessions.push_back(entry);
        }
        result["sessions"] = sessions;
        return result;
    }

    static session::ClientSession* FindInitializedSession(session::ClientHost& host, std::uint64_t id) noexcept
    {
        auto& sessions = host.Sessions();
        const auto found = std::ranges::find_if(sessions, [id](const auto& entry) {
            return entry.id == id && entry.initialized;
        });
        return found == sessions.end() ? nullptr : &found->session;
    }

    // 调用端已离开取队列的临界区。只在新桥第一次列会话时分配，不能按每次管道断开回收。
    void BridgeInfo(YAML::Node& response, const Request& request)
    {
        std::lock_guard lock(mutex_);
        if (!IsBridgeLease(request.id) && ParseRequestId(request.id) == std::uint64_t{1} && issued_ < MaxJsonSafeInteger) {
            if (leases_.size() >= MaxBridgeIdentities) {
                auto oldest = leases_.end();
                for (auto it = leases_.begin(); it != leases_.end(); ++it) {
                    if (oldest != leases_.end() && oldest->second.touched <= it->second.touched) continue;
                    const bool busy = std::ranges::any_of(requests_, [&](const auto& entry) {
                        return !entry.second->reply && entry.first.starts_with(it->first);
                    });
                    if (!busy) oldest = it;
                }
                if (oldest != leases_.end()) {
                    leases_.erase(oldest);
                    ++recycled_;
                    lastRecycleMs_ = static_cast<std::uint64_t>(
                        std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - started_).count());
                }
            }
            if (leases_.size() < MaxBridgeIdentities) {
                auto token = instanceId_.substr(0, 12) + "ec01" + std::string(16, '0');
                auto number = ++issued_;
                for (auto pos = token.size(); number; number >>= 4)
                    token[--pos] = "0123456789abcdef"[number & 15u];
                leases_.emplace(token, Lease{1, submissions_});
                response["bridge_lease"] = json::String(token);
            }
        }
        auto stats = json::Object();
        stats["submissions"] = json::Unsigned(submissions_);
        stats["status_queries"] = json::Unsigned(queries_);
        stats["uptime_ms"] = json::Unsigned(static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - started_).count()));
        stats["unfinished"] = json::Unsigned(requests_.size() - completed_.size());
        stats["cached"] = json::Unsigned(completed_.size());
        stats["cached_bytes"] = json::Unsigned(cachedBytes_);
        stats["leases"] = json::Unsigned(leases_.size());
        stats["legacy_writers"] = json::Unsigned(highWater_.size());
        stats["lease_limit"] = json::Unsigned(MaxBridgeIdentities);
        stats["recycled"] = json::Unsigned(recycled_);
        stats["last_recycle_uptime_ms"] = json::Unsigned(lastRecycleMs_);
        response["result"]["bridge_stats"] = stats;
    }

    Reply DispatchHostSession(session::ClientHost& host, const Request& request)
    {
        if (request.method == ListSessionsMethod) {
            if (request.requestedSession != 0 || request.args.size() != 0)
                return ErrorReply(request.id, "invalid_params", "会话列表方法不接受会话 ID 或参数。");
            auto response = Response(request.id, "completed", 0);
            response["result"] = ListSessions(host);
            BridgeInfo(response, request);
            return EncodeReply(response);
        }

        if (request.args.size() != 0)
            return ErrorReply(request.id, "invalid_params", "会话操作不接受额外参数。");

        auto id = request.requestedSession;
        if (request.method == CreateSessionMethod) {
            if (id != 0)
                return ErrorReply(request.id, "invalid_params", "新建会话不接受会话 ID。");
            id = platform::CreateClientSession(false);
            if (id == 0)
                return ErrorReply(request.id, "session_create_failed", "客户端未能初始化并选中新会话。");
        } else {
            if (id == 0)
                return ErrorReply(request.id, "invalid_params", "必须指定会话 ID。");
            auto* const target = FindInitializedSession(host, id);
            if (!target)
                return ErrorReply(request.id, "session_unavailable", "指定会话不存在或尚未初始化。");
            if (request.method == CloseSessionMethod) {
                if (host.SessionCount() == 1)
                    return ErrorReply(request.id, "last_session", "最后一个会话请使用 game_close_client。", id);
                if (!CanCloseSession(*target))
                    return ErrorReply(request.id, "session_busy", "请先正常登出并回到稳定登录页。", id);
                if (platform::CloseSessionWindow(id) != platform::CloseSessionResult::closed)
                    return ErrorReply(request.id, "session_close_failed", "客户端未能关闭指定会话。", id);
            } else if (!host.SelectSession(id)) {
                return ErrorReply(request.id, "session_select_failed", "客户端未能切换至指定会话。", id);
            }
        }

        auto result = json::Object();
        result["ok"] = json::Boolean(true);
        result["status"] = json::String("applied");
        result["session_id"] = json::Unsigned(id);
        result["current_session_id"] = json::Unsigned(host.CurrentId());
        auto response = Response(request.id, "completed", id);
        response["result"] = result;
        return EncodeReply(response);
    }

    bool Pump(session::ClientHost& host)
    {
        if (inputRequest_) {
            auto& input = *inputRequest_;
            if (Clock::now() < input.request->deadline && input.request->actualSession == host.CurrentId()) return false;
            if (auto* const previous = FindInitializedSession(host, input.request->actualSession)) {
                const platform::AutomationInputScope scope(*previous);
                input.Release();
            }
            input.Fail("INPUT_INTERRUPTED", "输入期间会话已切换或请求已超时。");
            FinishInputFrame(host);
        }
        if (frameRequest_) return true;
        std::shared_ptr<Request> request;
        session::ClientSession* target = nullptr;
        {
            // 只在帧边界取一项，不等管道或网络线程。所有宿主和会话对象均由主线程访问。
            std::unique_lock lock(mutex_, std::try_to_lock);
            if (!lock.owns_lock()) return false;
            ExpireQueued(Clock::now());
            if (pending_.empty()) return false;
            request = std::move(pending_.front());
            pending_.pop_front();
            if (!IsHostSessionMethod(request->method)) {
                const auto id = request->requestedSession == 0 ? host.CurrentId() : request->requestedSession;
                target = FindInitializedSession(host, id);
                if (target) request->actualSession = id;
            }
            if (Clock::now() >= request->deadline) {
                requests_.erase(request->id);
                return false;
            }
            request->running = true;
        }
        if (request->method == CaptureFrameMethod && target && target == host.CurrentSession()) {
            frameRequest_ = std::move(request);
            return true;
        }
        if (IsUiInputMethod(request->method) && target && target == host.CurrentSession()) {
            ActiveInput input{request, {}};
            const auto prepared = PrepareUiInput(request->method, request->args, input.input);
            if (prepared["ok"].as<bool>()) inputRequest_ = std::move(input);
            else Dispatch(host, request, target, false, &prepared);
            return false;
        }

        Dispatch(host, request, target, false);
        return false;
    }

    void FinishFrame(session::ClientHost& host, bool currentFrameReady)
    {
        auto request = std::move(frameRequest_);
        if (!request) return;
        if (Clock::now() >= request->deadline) {
            std::lock_guard lock(mutex_);
            requests_.erase(request->id);
            return;
        }
        Dispatch(host, request, FindInitializedSession(host, request->actualSession), currentFrameReady);
    }

    void FinishInputFrame(session::ClientHost& host)
    {
        if (!inputRequest_ || !inputRequest_->finished) return;
        auto input = std::move(*inputRequest_);
        inputRequest_.reset();
        auto result = json::Object();
        result["ok"] = json::Boolean(input.error == nullptr);
        if (input.error) {
            auto error = json::Object();
            error["code"] = json::String(input.error);
            error["message"] = json::String(input.message);
            result["error"] = error;
        } else {
            result["status"] = json::String("applied");
        }
        Dispatch(host, input.request, FindInitializedSession(host, input.request->actualSession), false, &result);
    }

    void Dispatch(session::ClientHost& host, const std::shared_ptr<Request>& request,
        session::ClientSession* target, bool currentFrameReady, const YAML::Node* result = nullptr)
    {
        Reply reply;
        try {
            if (IsHostSessionMethod(request->method)) {
                // 此类请求只在帧头消费，进入宿主会话列表遍历前完成。
                reply = DispatchHostSession(host, *request);
            } else if (!target) {
                reply = ErrorReply(request->id, "session_unavailable", "指定或当前会话不可用。");
            } else {
                auto response = Response(request->id, "completed", request->actualSession);
                if (result) {
                    response["result"] = *result;
                } else if (target != host.CurrentSession() && !ReadsBackgroundSession(request->method)) {
                    response["result"] = SessionNotCurrent();
                } else {
                    response["result"] = ExecuteGameAutomation(*target, request->method, request->args, currentFrameReady);
                }
                reply = EncodeReply(response);
            }
        } catch (const ResponseTooLarge&) {
            reply = TryDispatchError(*request, "response_too_large", "客户端操作结果超出响应大小限制。");
        } catch (...) {
            reply = TryDispatchError(*request, "client_error", "客户端处理操作时发生错误。");
        }
        std::lock_guard lock(mutex_);
        if (reply) {
            try {
                CacheLocked(request, std::move(reply));
                return;
            } catch (...) { /* 保留高水位，已执行操作不可重放。 */ }
        }
        requests_.erase(request->id);
    }

    static Reply TryDispatchError(const Request& request, const char* code, const char* text) noexcept
    {
        try {
            return ErrorReply(request.id, code, text, request.actualSession);
        } catch (...) {
            return {};
        }
    }
};

ClientAutomation::ClientAutomation() noexcept = default;
ClientAutomation::~ClientAutomation() = default;

std::uint32_t ClientAutomation::Start(std::wstring_view name) noexcept
{
    if (name.empty()) return ERROR_SUCCESS;
    if (!ValidPipeName(name)) return ERROR_INVALID_NAME;
    if (impl_) return ERROR_ALREADY_EXISTS;
    try {
        auto state = std::make_unique<Impl>();
        const auto result = state->Start(name);
        if (result == ERROR_SUCCESS) impl_ = std::move(state);
        return result;
    } catch (...) {
        return ERROR_NOT_ENOUGH_MEMORY;
    }
}

bool ClientAutomation::Pump(session::ClientHost& host) noexcept
{
    if (impl_) {
        try { return impl_->Pump(host); } catch (...) { /* 自动化失败不改变普通客户端生命周期。 */ }
    }
    return false;
}

void ClientAutomation::FinishFrame(session::ClientHost& host, bool currentFrameReady) noexcept
{
    if (impl_) {
        try { impl_->FinishFrame(host, currentFrameReady); } catch (...) { /* 自动化失败不改变普通客户端生命周期。 */ }
    }
}

bool ClientAutomation::HasInputFrame() const noexcept
{
    return impl_ && impl_->inputRequest_.has_value();
}

void ClientAutomation::ApplyInputFrame(session::ClientSession& session) noexcept
{
    if (!HasInputFrame()) return;
    auto& input = *impl_->inputRequest_;
    try {
        input.Apply(session);
    } catch (...) {
        input.Release();
        input.Fail("INPUT_UNAVAILABLE", "当前会话处理输入时发生异常。");
    }
}

void ClientAutomation::FinishInputFrame(session::ClientHost& host) noexcept
{
    if (impl_) {
        try { impl_->FinishInputFrame(host); } catch (...) { /* 自动化失败不改变普通客户端生命周期。 */ }
    }
}

void ClientAutomation::Stop() noexcept
{
    impl_.reset();
}

} // namespace cg::automation
