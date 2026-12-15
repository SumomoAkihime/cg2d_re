#pragma once

#include "cg/session/ClientSession.hpp"
#include "cg/tactical/TacticalControl.hpp"

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <list>
#include <string>
#include <vector>

namespace cg::session {

// 进程级宿主；主循环串行调度已初始化项，集合及当前项只能在帧边界改变。
class ClientHost final {
public:
    struct MenuEntry {
        std::uint64_t id;
        std::wstring label;
        bool selected;
        bool disconnected;
        std::wstring details; // 标题Tab及悬停共用的等级和HP/FP快照，不用于系统窗口标题。
    };

    struct SessionEntry {
        explicit SessionEntry(std::uint64_t value) : id(value) {}
        const std::uint64_t id; // 菜单项与关闭请求的稳定身份，不是账号或角色编号。
        ClientSession session;
        bool initialized = false; // 只有完整会话初始化成功后才允许调度和关闭保存。
    };

    ClientHost()
    {
        sessions_.emplace_back(1);
        current_ = sessions_.begin();
    }
    ~ClientHost() = default;
    ClientHost(const ClientHost&) = delete;
    ClientHost& operator=(const ClientHost&) = delete;
    ClientHost(ClientHost&&) = delete;
    ClientHost& operator=(ClientHost&&) = delete;

    [[nodiscard]] ClientSession& FirstSession() noexcept { return sessions_.front().session; }
    [[nodiscard]] ClientSession* CurrentSession() noexcept
    {
        return current_ == sessions_.end() ? nullptr : &current_->session;
    }
    [[nodiscard]] std::uint64_t CurrentId() const noexcept
    {
        return current_ == sessions_.end() ? 0 : current_->id;
    }
    [[nodiscard]] std::size_t SessionCount() const noexcept { return sessions_.size(); }
    [[nodiscard]] tactical::ControlCoordinator& TacticalControl() noexcept { return tacticalControl_; }
    [[nodiscard]] std::list<SessionEntry>& Sessions() noexcept { return sessions_; }
    [[nodiscard]] const std::list<SessionEntry>& Sessions() const noexcept { return sessions_; }
    [[nodiscard]] std::wstring CurrentLabel();
    [[nodiscard]] std::vector<MenuEntry> MenuEntries();
    [[nodiscard]] ClientSession* FindSession(const std::uint64_t id) noexcept
    {
        for (auto& entry : sessions_) {
            if (entry.id == id) return &entry.session;
        }
        return nullptr;
    }

    // 只创建稳定对象；初始化成功后调用方再选中，失败不改变原当前会话。
    [[nodiscard]] SessionEntry& AddSession()
    {
        sessions_.emplace_back(nextId_);
        try {
            auto& target = sessions_.back().session.WorldScene().slideTransition.lines;
            const auto extent = sessions_.front().session.WorldScene().slideTransition.lines.speed.size();
            target.speed.resize(extent);
            target.x.resize(extent);
            target.y.resize(extent);
        } catch (...) {
            sessions_.pop_back();
            throw;
        }
        ++nextId_;
        return sessions_.back();
    }

    // 取消切出会话IME，原生关联成功后发布身份并同步普通/文件音乐输出。
    [[nodiscard]] bool SelectSession(std::uint64_t id) noexcept;

    // 仅移除已保存、断线且完成会话资源清理的对象；当前项优先切向下一项。
    [[nodiscard]] bool RemoveSession(const std::uint64_t id) noexcept
    {
        for (auto it = sessions_.begin(); it != sessions_.end(); ++it) {
            if (it->id != id) continue;
            if (it == current_) {
                const auto next = std::next(it);
                current_ = next != sessions_.end() ? next
                    : (it == sessions_.begin() ? sessions_.end() : std::prev(it));
            }
            sessions_.erase(it);
            return true;
        }
        return false;
    }

private:
    std::list<SessionEntry> sessions_;
    std::list<SessionEntry>::iterator current_;
    std::uint64_t nextId_ = 2;
    tactical::ControlCoordinator tacticalControl_;
};

[[nodiscard]] ClientHost& GetClientHost() noexcept;

} // namespace cg::session
