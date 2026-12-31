namespace {

void TimelineText(const ControlBounds& bounds, std::wstring_view text, std::int8_t color = 0)
{
    const int width = bounds.right - bounds.left;
    if (text.empty() || width <= 0) return;
    constexpr int font = 12;
    const auto caption = PartyName(std::wstring(text), width);
    const int x = bounds.left + std::max(0, (width - render::TextMeasure(caption, font)) / 2);
    const int y = bounds.top + (bounds.bottom - bounds.top - render::GetFontMetrics(font).sHeight) / 2;
    Label(x, y, bounds.right - x, caption, color);
}

void TimelineDiamond(int x, int y, std::uint32_t color, std::uint8_t layer)
{
    Box(x, y - 2, 1, 5, color, layer);
    Box(x - 1, y - 1, 3, 3, color, layer);
    Box(x - 2, y, 5, 1, color, layer);
}

void DrawTimelineFrame(const ControlBounds& rail)
{
    const int x = rail.left, y = rail.top, width = rail.right - x, height = rail.bottom - y;
    // Step the corners at native size so the metal rim stays sharp at every width.
    const auto plate = [&](int inset, int corner, std::uint32_t color, std::uint8_t layer) {
        const int w = width - 2 * inset, h = height - 2 * inset;
        Box(x + inset + corner, y + inset, w - 2 * corner, h, color, layer);
        Box(x + inset, y + inset + corner, w, h - 2 * corner, color, layer);
    };
    Box(x + 2, y + 2, width, height, 0xB02D271Bu, 194);
    plate(0, 4, 0xFF674B2Cu, 195);
    plate(1, 3, 0xFFF5D991u, 196);
    plate(2, 3, 0xFF9D7541u, 197);
    plate(3, 2, 0xFF17373Du, 198);
    Box(x + 6, y + 3, width - 12, 12, 0xFF1E4348u, 199);
    for (int end : {x + 8, rail.right - 9}) {
        TimelineDiamond(end, y + 7, 0xFFE9C678u, 201);
        TimelineDiamond(end, rail.bottom - 8, 0xFFC6964Du, 201);
    }
}

std::uint32_t TimelineBonusColor(AtBonusKind kind)
{
    switch (kind) {
    case AtBonusKind::Hp: return 0xFF38604Cu;
    case AtBonusKind::Mp: return 0xFF315C78u;
    case AtBonusKind::Cp: return 0xFF75532Au;
    case AtBonusKind::Critical: return 0xFF764433u;
    case AtBonusKind::None: return 0;
    }
    return 0;
}

void DrawTimelineNode(session::ClientSession& session, const TimelineEntry& entry,
    const ControlBounds& rect, bool acting, bool focused)
{
    const int x = rect.left, y = rect.top, width = rect.right - x, height = rect.bottom - y;
    const auto edge = acting ? 0xFFFFD47Au : focused ? 0xFF94D6B0u : 0xFF967346u;
    Box(x + 2, y, width - 4, height, edge, 200);
    Box(x, y + 2, width, height - 4, edge, 200);
    Box(x + 1, y + 1, width - 2, 1, acting ? 0xFFFFEBB6u : 0xFFD6B06Cu, 201);
    const int border = acting || focused ? 2 : 1;
    Box(x + border, y + border, width - 2 * border, height - 2 * border,
        entry.unit->enemy ? 0xFF352F35u : acting ? 0xFF2F5556u : 0xFF21434Au, 201);
    DrawTacticalPortrait(session, *entry.unit, x + 4, y + 2, width - 8, height - 4, false, 202);

    const auto stage = entry.badge.empty() && acting ? L"行" : entry.badge;
    if (!stage.empty()) {
        const ControlBounds badge{x + 2, y + 2, x + 17, y + 16};
        Box(badge.left, badge.top, 15, 14, acting ? 0xFF765321u : 0xFF215861u, 203);
        TimelineText(badge, stage, 4);
    }
    const auto bonus = AtBonusLabel(entry.bonus);
    if (!bonus.empty()) {
        const int tag = render::TextMeasure(bonus, 12) + 6;
        const ControlBounds badge{rect.right - tag - 1, rect.bottom - 15, rect.right - 1, rect.bottom - 1};
        Box(badge.left, badge.top, tag, 14, 0xFFD0A358u, 203);
        Box(badge.left + 1, badge.top + 1, tag - 2, 12, TimelineBonusColor(entry.bonus), 204);
        TimelineText(badge, bonus);
    }
}

ControlBounds DrawTimelineDetail(session::ClientSession& session, const ControlBounds& rail,
    const ControlBounds& tile, const TimelineEntry& entry)
{
    constexpr int width = 194, height = 55, gap = 6;
    if (rail.top < height + gap + 8 || platform::gWindowWidth < width + 16) return {};
    const int middle = (tile.left + tile.right) / 2;
    const auto* controls = session.Tactical().controls.get();
    const int y = rail.top - gap - height - (controls && controls->selection ? 26 : 0);
    if (y < 6) return {};
    for (const int x : {middle - width / 2, tile.left - width - gap, tile.right + gap}) {
        const int left = std::clamp(x, 8, platform::gWindowWidth - width - 8);
        const ControlBounds bounds{left, y, left + width, y + height};
        if (NativeWindowsObscure(session, bounds.left, bounds.top, bounds.right, bounds.bottom)) continue;
        DrawStatusFrame(bounds, 204, entry.unit->enemy ? 0xFFFFD0BBu : 0xFFFFFFFFu);
        auto name = DisplayName(*entry.unit);
        if (entry.unit->mercenary) name = L"佣兵 · " + name;
        TimelineText({bounds.left + 16, y, bounds.right - 16, y + 18}, name);
        std::wstring line = L"AT " + std::to_wstring(entry.at);
        if (!entry.mark.empty()) {
            line += L" · ";
            line += entry.mark;
        }
        Label(left + 9, y + 21, width - 18, PartyName(std::move(line), width - 18),
            static_cast<std::int8_t>(0x8C));
        const auto hint = AtBonusHint(entry.bonus);
        if (!hint.empty())
            Label(left + 9, y + 36, width - 18, PartyName(std::wstring(hint), width - 18),
                static_cast<std::int8_t>(0x93));
        return bounds;
    }
    return {};
}

TimelineEntry CurrentTimelineEntry(session::ClientSession& session, const Snapshot& state, const Unit& actor)
{
    const auto& battle = session.Tactical();
    const auto atNode = state.atBonus ? state.atBonus->current : -1;
    std::wstring_view phase = battle.view && battle.view->rehearsal ? L"战技演练"
        : CommandFrameReady(session) ? L"当前输入" : L"当前行动";
    std::wstring_view badge;
    if (!state.action && actor.id == atNode) {
        const auto cast = std::ranges::find(state.casts, actor.id, &Cast::unit);
        if (cast != state.casts.end()) {
            const bool physical = cast->prepare == Preparation::Physical;
            phase = physical ? L"准备完成" : L"咏唱释放";
            badge = physical ? L"备" : L"咏";
        }
    }
    if (state.action && state.action->escape) {
        switch (*state.action->escape) {
        case EscapeResult::Failed: phase = L"逃跑失败"; break;
        case EscapeResult::Escaped: phase = L"逃跑成功"; break;
        case EscapeResult::Feigned: phase = L"虚死为上"; break;
        }
    } else if (state.action && state.action->kind == Kind::Defend) {
        phase = L"防御";
    } else if (state.action && state.action->kind == Kind::Transform) {
        phase = state.action->transformMode == 1 ? L"精灵变身" : L"解除变身";
    } else if (state.action && state.action->item) {
        switch (state.action->item->type) {
        case ItemKind::Recovery: phase = L"使用恢复道具"; break;
        case ItemKind::Bomb: phase = L"投掷炸弹"; break;
        case ItemKind::Seal: phase = state.action->item->captured ? L"封印成功" : L"封印失败"; break;
        }
    } else if (state.action && state.action->pet) {
        const auto& pet = *state.action->pet;
        phase = pet.added ? (pet.removed ? L"更换宠物" : L"召唤宠物")
            : pet.removed ? L"收回宠物" : L"宠物指令已执行";
    } else if (state.action && state.action->kind == Kind::Wait) {
        phase = L"待命";
    } else if (state.action && state.action->phase == Phase::Cast) {
        const bool physical = state.action->prepare == Preparation::Physical;
        phase = physical ? L"正在准备" : L"正在咏唱";
        badge = physical ? L"备" : L"咏";
    } else if (state.action && state.action->phase == Phase::Release) {
        phase = L"正在释放";
        badge = L"释";
    }
    const auto* award = LatestAtBonusAward(state);
    const auto bonus = award && award->unit == actor.id && (state.action || actor.id == atNode)
        ? award->kind : AtBonusKind::None;
    return {&actor, state.now, 0, phase, badge, bonus};
}

void DrawBattleTimeline(session::ClientSession& session, const Snapshot& visual, const Snapshot& schedule,
    const Timing* timing, const Unit* actor)
{
    auto* controls = session.Tactical().controls.get();
    if (controls) {
        controls->timeline = {};
        controls->timelineHeading = {};
        controls->timelineDetail = {};
        controls->timelineNodes = {};
    }
    const auto rail = TimelineBounds(&visual);
    const int width = rail.right - rail.left;
    if (visual.opening || width < 125 || rail.top < 1) return;
    const int titleWidth = width >= 440 ? 126 : 49;
    const int framePadding = 8, gap = width >= 440 ? 9 : 4;
    const int tileWidth = std::min(68, (width - titleWidth - 2 * framePadding - 4 * gap) / kVisibleTimelineNodes);
    if (tileWidth < 22) return;
    const auto rows = Timeline(schedule, timing);
    const int count = static_cast<int>(rows.size());
    constexpr int forecasts = kVisibleTimelineNodes - 1;
    int scroll = controls ? controls->timelineScroll : 0;
    const bool gamepad = controls && controls->gamepadTimelineRow >= 0;
    if (gamepad) {
        auto& row = controls->gamepadTimelineRow;
        row = std::min(row, count);
        if (row > 0) scroll = std::clamp(scroll, std::max(0, row - forecasts), row - 1);
    }
    scroll = std::clamp(scroll, 0, std::max(0, count - forecasts));
    const int end = std::min(count, scroll + forecasts);
    const bool acceptsPointer = platform::IsSessionInputTarget(session) && platform::IsClientWindowForeground();
    const auto* mouse = acceptsPointer ? session.UiFrame().mouse.state.get() : nullptr;
    const bool showHover = mouse && mouse->drawingSuppression == 0;
    const int mx = showHover ? mouse->mouseX.Peek() : -1, my = showHover ? mouse->mouseY.Peek() : -1;
    const ControlBounds heading{rail.left + 4, rail.top + 4, rail.left + titleWidth - 2, rail.bottom - 4};
    DrawTimelineFrame(rail);
    const bool titleHover = heading.Contains(mx, my) && !NativeWindowsObscure(session, mx, my, mx + 1, my + 1);
    if (titleHover) Box(heading.left + 2, heading.top + 2, titleWidth - 10, kTimelineHeight - 12, 0xFF295258u, 200);
    const auto title = titleWidth > 49 ? L"行动顺序" : L"AT";
    TimelineText({heading.left, heading.top, heading.right - 10, heading.bottom}, title, 4);
    TimelineText({heading.right - 15, heading.top, heading.right - 2, heading.bottom},
        controls && controls->timelinePinnedRow >= 0 ? L"−" : L"+", 4);
    Box(heading.right + 1, rail.top + 11, 1, kTimelineHeight - 22, 0xAFB59653u, 201);

    struct DetailCandidate {
        ControlBounds bounds;
        TimelineEntry entry;
    };
    std::optional<DetailCandidate> detail;
    bool detailHovered = false;
    int x = rail.left + titleWidth + framePadding;
    int index = 0;
    const auto draw = [&](const TimelineEntry& entry, int ordinal) {
        const ControlBounds rect{x, rail.top + 5, x + tileWidth, rail.bottom - 5};
        const bool hovered = rect.Contains(mx, my) && !NativeWindowsObscure(session, mx, my, mx + 1, my + 1);
        const bool selected = controls && (gamepad ? controls->gamepadTimelineRow : controls->timelinePinnedRow) == ordinal;
        DrawTimelineNode(session, entry, rect, ordinal == 0, selected || hovered);
        if (controls) controls->timelineNodes[index] = {rect, entry.unit->id, ordinal, entry.bonus};
        if ((hovered && !gamepad) || (selected && !detailHovered)) detail = DetailCandidate{rect, entry};
        detailHovered |= hovered && !gamepad;
        x += tileWidth + gap;
        ++index;
    };
    if (actor) draw(CurrentTimelineEntry(session, visual, *actor), 0);
    for (int at = scroll; at < end; ++at) draw(rows[at], at + 1);
    if (rail.right - x > 40) {
        const int y = (rail.top + rail.bottom) / 2;
        Box(x + 5, y, rail.right - x - 23, 1, 0xB5B69858u, 201);
        TimelineDiamond(rail.right - 17, y, 0xFFE1BE72u, 202);
    }
    if (controls) {
        controls->timeline = rail;
        controls->timelineHeading = heading;
        controls->timelineScroll = scroll;
        if (detail && !MercenaryTacticsOpen(*controls))
            controls->timelineDetail = DrawTimelineDetail(session, rail, detail->bounds, detail->entry);
    }
}

} // namespace
