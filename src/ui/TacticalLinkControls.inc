// 同一组选择供鼠标、键盘和手柄使用。只保留战位号，确认时从行动者会话重新校验。
namespace {

void LinkBack(ControlsState& controls)
{
    if (controls.linkTarget >= 0) {
        controls.linkTarget = controls.linkCell = -1;
    } else if (controls.linkMembers.size() > 1) {
        controls.linkMembers.pop_back();
    } else {
        controls.selection.reset();
        controls.linkMembers.clear();
    }
    controls.linkPanel = controls.linkConfirm = controls.linkBack = {};
    controls.highlight = {};
    controls.gamepadAimUnit = controls.gamepadAimCell = -1;
}

const Unit* LinkUnitAt(const Snapshot& state, int cell, int preferred)
{
    if (!ValidCell(cell)) return nullptr;
    for (const auto& unit : state.units) {
        if (EligibleRecipient(unit, false) && Footprint(unit).test(cell)
            && (preferred < 0 || preferred == unit.id)) return &unit;
    }
    return nullptr;
}

void LinkSplash(Highlight& h, const Snapshot& state, const Unit& target, int cell)
{
    const int count = static_cast<int>(h.linkMembers.size());
    const Area circle{.shape = Shape::Circle, .diameter = 2 * count - 1, .fromTemplate = true};
    h.areaCenter = h.hoverCell = cell;
    h.targetUnit = target.id;
    h.targetCells.set(cell);
    h.area = TacticalAreaCells(circle, cell, cell, 0);
    h.circleRadius = static_cast<float>(count - 1);
    h.linkVictims.push_back(target.id);
    h.affected = Footprint(target);
    std::vector<std::tuple<int, int, int>> ranked;
    for (const auto& unit : state.units) {
        if (!unit.enemy || unit.id == target.id || !EligibleRecipient(unit, false)) continue;
        const auto overlap = Footprint(unit) & h.area;
        if (overlap.none()) continue;
        auto key = std::pair{2 * kBoardCells, kBoardCells};
        for (int c = 0; c < kBoardCells; ++c) {
            if (!overlap.test(c)) continue;
            const auto [x, y] = Difference(cell, c);
            key = std::min(key, std::pair{x * x + y * y, c});
        }
        ranked.emplace_back(key.first, key.second, unit.id);
    }
    std::ranges::sort(ranked);
    for (const auto& row : ranked) {
        const auto id = std::get<2>(row);
        const auto cells = Footprint(*FindUnit(state, id));
        if (static_cast<int>(h.linkVictims.size()) > count) {
            h.possible |= cells;
        } else {
            h.linkVictims.push_back(id);
            h.guaranteed |= cells;
            h.affected |= cells;
        }
    }
}

void ConfirmLink(session::ClientSession& session, ControlsState& controls, const Snapshot& state)
{
    if (controls.linkTarget < 0 || controls.linkRevision != state.revision) {
        if (controls.linkTarget >= 0) LinkBack(controls);
        return;
    }
    const auto members = controls.linkMembers;
    MarkTacticalManualInput(session);
    if (SubmitAction(session, Kind::Link, controls.linkTarget, controls.linkCell + 1, 0, members)
        && session.Tactical().controls.get() == &controls) {
        controls.selection.reset();
        controls.linkMembers.clear();
        controls.linkTarget = controls.linkCell = -1;
        controls.linkPanel = controls.linkConfirm = controls.linkBack = {};
        controls.highlight = {};
        controls.ready = false;
        HideMenus(session, controls);
    }
}

void UpdateLink(session::ClientSession& session, ControlsState& controls, const Snapshot& state,
    int cell, int preferred, bool activate, bool reorder)
{
    auto& members = controls.linkMembers;
    auto& h = controls.highlight;
    h = {};
    const auto* actor = FindUnit(state, state.active);
    if (!actor || members.empty() || members.front() != state.active) {
        controls.selection.reset();
        return;
    }
    const auto current = link::Check(state, members);
    if (controls.linkTarget >= 0 && (!current.Valid() || controls.linkRevision != state.revision
        || !current.targets.test(controls.linkTarget) || !ValidCell(controls.linkCell)
        || !current.common.test(controls.linkCell))) {
        LinkBack(controls);
        h.linkHint = L"战况已变化，请重新选择目标";
        return;
    }
    h.linkMembers = members;
    h.linkCommon = current.common;
    h.linkTargets = current.targets;
    h.originCell = actor->cell;
    for (std::size_t i = 0; i < members.size() && i < h.linkRanges.size(); ++i)
        if (const auto* member = FindUnit(state, members[i])) h.linkRanges[i] = link::Range(*member);
    if (controls.linkTarget >= 0) {
        if (const auto* target = FindUnit(state, controls.linkTarget)) LinkSplash(h, state, *target, controls.linkCell);
        h.linkHint = L"请核对每位成员的 CP 和下次行动时点";
        if (activate) ConfirmLink(session, controls, state);
        return;
    }
    const auto* focus = LinkUnitAt(state, cell, preferred);
    const bool gamepad = controls.gamepadAimStarted && !controls.gamepadPointerMode;
    h.linkHint = !current.Valid() ? current.error : members.size() == 1
        ? L"选同伴加入 · 黄圈为各自射程，金色为共同射程"
        : gamepad ? L"选择敌人预览连携 · 选择已加入的同伴可以撤回"
        : L"点敌人查看连携 · 再点同伴撤回 · Shift 点击调到前一位";
    if (!focus) return;
    h.hoverCell = cell;
    if (focus->enemy) {
        if (!current.Valid()) return;
        if (members.size() < 2) { h.linkHint = L"先选择一名同伴"; return; }
        if (!current.targets.test(focus->id)) { h.linkHint = L"该敌人不在共同射程内"; return; }
        const int aim = link::AimCell(*actor, *focus, current.common, preferred >= 0 ? -1 : cell);
        if (!ValidCell(aim)) return;
        LinkSplash(h, state, *focus, aim);
        h.linkHint = std::format(L"{} 人连携 · 主目标 {} · 波及 {} 名{}",
            members.size(), DisplayName(*focus), h.linkVictims.size() - 1, gamepad ? L"" : L" · 点击查看费用");
        if (activate) {
            controls.linkTarget = focus->id;
            controls.linkCell = aim;
            controls.linkRevision = state.revision;
        }
        return;
    }
    auto proposed = members;
    const auto selected = std::ranges::find(proposed, focus->id);
    if (selected != proposed.end()) {
        const auto index = static_cast<int>(selected - proposed.begin());
        h.linkHint = std::format(L"第 {} 位 · {} · {} CP · {}% · 下次 AT {}",
            index + 1, focus->name, link::Cost(index), link::Scale(index), focus->linkAt[index]);
        if (!index) return;
        if (reorder && index > 1) {
            std::iter_swap(selected, selected - 1);
            h.linkHint += L" · 提前一位";
        } else {
            proposed.erase(selected);
            h.linkHint += gamepad ? L" · 可以撤回" : L" · 点击撤回";
        }
    } else {
        if (members.size() >= 4) { h.linkHint = L"连携已满四位，请先撤回一位"; return; }
        h.linkHover = link::Range(*focus);
        proposed.push_back(focus->id);
        const auto index = static_cast<int>(members.size());
        h.linkHint = std::format(L"{} · {} CP · 已学 {} 人 · 职阶上限 {} 人 · 下次 AT {}",
            focus->name, link::Cost(index), std::max(0, focus->linkLearned), LinkRankLimit(focus->linkRank),
            focus->linkAt[index]);
    }
    const auto preview = link::Check(state, proposed);
    if (proposed.size() > members.size()) {
        h.linkCommon = preview.common;
        h.linkTargets = preview.targets;
        h.linkHint += std::format(L" · 共攻 {} 敌", preview.targets.count());
    }
    if (!preview.Valid()) { h.linkHint = preview.error; return; }
    if (activate) members = std::move(proposed);
}

void DrawLinkConfirmation(ControlsState& controls, const Snapshot& state, int mouseX, int mouseY)
{
    const auto* enemy = FindUnit(state, controls.linkTarget);
    std::array<const Unit*, 4> members{};
    if (!enemy || controls.linkMembers.size() < 2 || controls.linkMembers.size() > members.size()) return;
    const int count = static_cast<int>(controls.linkMembers.size());
    for (int i = 0; i < count; ++i) {
        members[i] = FindUnit(state, controls.linkMembers[i]);
        if (!members[i]) return;
    }
    const int width = std::min(374, platform::gWindowWidth - 24);
    const int height = 118 + count * 24;
    const int x = (platform::gWindowWidth - width) / 2, y = std::max(4, (TacticalPartyTop() - height) / 2);
    if (std::ranges::any_of(controls.linkMembers, [&](int id) { return !FindUnit(state, id); })) return;
    controls.linkPanel = {x, y, x + width, y + height};
    render::ClearTextQueueTail_456D50(5);
    const auto first = render::gGraphicQueue.count;
    const auto label = [](int left, int top, int span, std::wstring_view text, int color = 0x8C) {
        if (span <= 0 || text.empty()) return;
        const std::array<std::int32_t, 4> clip{left, top, left + span, top + 16};
        render::DrawText2_456670(static_cast<std::int16_t>(left), static_cast<std::int16_t>(top), 5, 12,
            static_cast<std::int8_t>(color), text, 0, &clip);
    };
    Box(x, y, width, height, 0xff80572cu, 222);
    Box(x + 2, y + 2, width - 4, height - 4, 0xffffedc9u, 223);
    Box(x + 5, y + 5, width - 10, 25, 0xff694d36u, 224);
    label(x + 16, y + 10, width - 32, std::format(L"{} 人连携    主目标  {}", count, enemy->name), 0x80);
    label(x + 18, y + 36, 117, L"出手顺序");
    label(x + 138, y + 36, 60, L"消耗");
    label(x + 206, y + 36, 62, L"倍率");
    label(x + 267, y + 36, 90, L"下次 AT");
    for (int i = 0; i < count; ++i) {
        const auto* member = members[i];
        const int top = y + 55 + i * 24;
        if (i % 2 == 0) Box(x + 8, top - 3, width - 16, 22, 0xffefd6adu, 224);
        label(x + 18, top, 114, std::format(L"{}  {}", i + 1, PartyName(member->name, 88)));
        label(x + 138, top, 65, std::format(L"{} CP", link::Cost(i)));
        label(x + 206, top, 61, std::format(L"{}%", link::Scale(i)));
        label(x + 267, top, 95, std::to_wstring(member->linkAt[i]));
    }
    std::wstring splash = L"波及";
    for (int id : controls.highlight.linkVictims) {
        if (id == enemy->id) continue;
        if (const auto* unit = FindUnit(state, id)) splash += L"  " + unit->name;
    }
    if (splash == L"波及") splash += L"  无";
    label(x + 16, y + height - 60, width - 32, PartyName(splash, width - 32));
    const auto button = [&](ControlBounds& bounds, int left, std::wstring_view title, std::uint32_t color) {
        bounds = {left, y + height - 35, left + 110, y + height - 9};
        Box(left, bounds.top, 110, 26, bounds.Contains(mouseX, mouseY) ? 0xff957140u : color, 225);
        label(left + 28, bounds.top + 5, 76, title, 0x80);
    };
    button(controls.linkBack, x + width / 2 - 118, L"重新选敌", 0xff75553cu);
    button(controls.linkConfirm, x + width / 2 + 8, L"确认出手", 0xff326554u);
    render::ClearTextQueueTail_456D50(5);
    render::QueueWindowStackRange(first, render::gGraphicQueue.count, 0x0FFE);
}

} // namespace
