-- LuaJIT 5.1. Keep legacy strategy globals out of the session UI namespace.
if type(WinMgr.OnAutoBattleEvent) ~= "function" or _G.TacticalAutoBattleHandle then return end
local chunk, reason = loadfile("lua/autobattle_base.lua")
if not chunk then
    print("[Lua] autobattle_base: " .. tostring(reason))
    return
end
local env = {}
for key, value in pairs(_G) do env[key] = value end
env._G = env
setfenv(chunk, env)
local ok, message = pcall(chunk)
if ok and type(env.AutoBattleEvent) == "function" then
    _G.TacticalAutoBattleHandle = WinMgr.OnAutoBattleEvent(env.AutoBattleEvent)
else
    print("[Lua] autobattle_base: " .. tostring(message))
end
