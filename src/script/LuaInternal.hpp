#pragma once

#include <lua.hpp>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <concepts>
#include <exception>
#include <string>
#include <string_view>
#include <vector>
#include "cg/platform/LegacyCryptInt.hpp"
#include "cg/text/Encoding.hpp"

namespace cg::network { class CgConnection; }
namespace cg::session { class ClientSession; }

namespace cg::script {

cg::network::CgConnection& GetLuaConnection(lua_State* state);
lua_State* GetLuaState(session::ClientSession& session);
bool IsLuaShuttingDown(lua_State* state);
void RegisterLuaData(lua_State* state);
void PushPlayer(lua_State* state);
void PushBattleEntry(lua_State* state, int slot);

// Release 默认关闭。启动前设置 CG2D_LUA_TRACEBACK=1 可启用控制台诊断。
inline bool LuaTraceEnabled() noexcept {
#ifdef MY_DEBUG
    return true;
#else
    static const bool enabled = [] {
        char value[2] {};
        std::size_t size = 0;
        return getenv_s(&size, value, sizeof value, "CG2D_LUA_TRACEBACK") == 0 && size == 2 && value[0] == '1';
    }();
    return enabled;
#endif
}

inline void LuaLogError(const char* stage, const char* detail) {
    if (LuaTraceEnabled())
        std::fprintf(stderr, "[LUA] %s: %.8192s\n", stage ? stage : "error", detail ? detail : "(nil)");
}

// C++文本/分配异常在C API边界转换；离开catch后再触发Lua错误跳转。
template<lua_CFunction Function> int SafeLuaCall(lua_State* L) {
    // lua_close中的脚本终结器不能重新创建已释放的窗口/事件或访问旧句柄。
    try {
        if (IsLuaShuttingDown(L)) return 0;
        return Function(L);
    }
    catch (const std::exception& error) { lua_pushstring(L, error.what()); }
    return lua_error(L);
}

// 使用 LuaJIT 的 C 接口，不向脚本开放 debug 库。
inline int LuaTracebackHandler(lua_State* L) {
    const char* message = lua_tostring(L, 1);
    luaL_traceback(L, L, message ? message : "(non-string Lua error)", 1);
    return 1;
}

inline int LuaProtectedCall(lua_State* L, int nargs, int nresults, int errfunc = 0) {
    if (errfunc != 0 || !LuaTraceEnabled() || !lua_checkstack(L, 1))
        return lua_pcall(L, nargs, nresults, errfunc);
    const int base = lua_gettop(L) - nargs;
    lua_pushcfunction(L, LuaTracebackHandler);
    lua_insert(L, base);
    const int result = lua_pcall(L, nargs, nresults, base);
    lua_remove(L, base);
    return result;
}

// Lua字符串沿既有GBK脚本/协议合同；只在宽文本边界转换。
inline void Push(lua_State* L, std::string_view value) { lua_pushlstring(L, value.data(), value.size()); }
inline void Push(lua_State* L, const std::string& value) { Push(L, std::string_view(value)); }
inline void Push(lua_State* L, const char* value) { lua_pushstring(L, value); }
inline void Push(lua_State* L, std::wstring_view value) { Push(L, text::ToGbk(value)); }
inline void Push(lua_State* L, const std::wstring& value) { Push(L, std::wstring_view(value)); }
inline void Push(lua_State* L, bool value) { lua_pushboolean(L, value); }
inline void Push(lua_State* L, platform::LegacyCryptInt& value) { lua_pushinteger(L, static_cast<std::int32_t>(value)); }
template<std::integral T> void Push(lua_State* L, T value) { lua_pushinteger(L, static_cast<lua_Integer>(value)); }
template<std::floating_point T> void Push(lua_State* L, T value) { lua_pushnumber(L, value); }
template<std::size_t N> void Push(lua_State* L, const std::array<char, N>& value) { lua_pushstring(L, value.data()); }
template<class T, std::size_t N> void Push(lua_State* L, const std::array<T, N>& value) {
    lua_createtable(L, static_cast<int>(N), 0);
    for (std::size_t i = 0; i < N; ++i) { Push(L, value[i]); lua_rawseti(L, -2, static_cast<int>(i + 1)); }
}
template<class T> void Field(lua_State* L, const char* key, T&& value) { Push(L, value); lua_setfield(L, -2, key); }

} // namespace cg::script
