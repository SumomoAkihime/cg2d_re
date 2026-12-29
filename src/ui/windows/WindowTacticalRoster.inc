// 由 WindowPetList.cpp 在 cg::ui::detail 内引入。编队草稿随连接与角色绑定，窗口不保存宠物指针。
namespace rosterWindow {

constexpr ElementId Close = 1, Refresh = 2, Save = 3, Balanced = 4, Solo = 5;
constexpr ElementId Select = 10, Active = 20, Fewer = 30, More = 40, Pet = 50;
constexpr ElementId Training = 6, LearnMember = 60, LearnPet = 70;
constexpr int RowTop = 100, RowHeight = 44;

static void Area(WindowInstance& window, ElementId id, int x, int y, int width, int height,
    WindowElementCallback callback, bool visible = true, bool enabled = true)
{
    auto* element = window.FindElementById(id);
    if (!element) element = &WindowRuntime_AddElement(window, id);
    element->type = WindowElementType_EventArea;
    element->x = x;
    element->y = y;
    element->width = width;
    element->height = height;
    element->visible = visible ? 1 : 0;
    element->hitable = enabled;
    element->mouseCallback = callback;
}

constexpr int Ink = 0x8C, Muted = 0xFC, White = 0x80, Gold = 0xF4;
constexpr int BodyFont = nativeMenuSkin::PanelCompactFont;

static std::wstring Fit(std::wstring_view label, int width, int font)
{
    if (render::TextMeasure(label, font) <= width) return std::wstring(label);
    constexpr std::wstring_view ellipsis = L"…";
    if (render::TextMeasure(ellipsis, font) > width) return {};
    const int available = width - render::TextMeasure(ellipsis, font);
    std::size_t end = label.size();
    while (end && render::TextMeasure(label.substr(0, end), font) > available)
        end = cg::text::Previous(label, end);
    return std::wstring(label.substr(0, end)) + std::wstring(ellipsis);
}

static void Text(const WindowInstance& window, int x, int y, int width, int height,
    std::wstring_view label, int color = Ink, int font = BodyFont, bool center = false)
{
    const auto face = static_cast<std::int8_t>(font);
    const auto fitted = Fit(label, width, face);
    const int left = x + (center ? std::max(0, (width - render::TextMeasure(fitted, face)) / 2) : 0);
    const int top = y + (height - render::GetFontMetrics(face).sHeight) / 2;
    const std::array<std::int32_t, 4> clip{window.x + x, window.y + y, window.x + x + width, window.y + y + height};
    render::DrawText2_456670(static_cast<std::int16_t>(window.x + left), static_cast<std::int16_t>(window.y + top),
        4, face, static_cast<std::int8_t>(color), fitted, 0, &clip);
}

static void Button(WindowInstance& window, ElementId id, std::wstring_view label, bool enabled = true, bool active = false)
{
    const auto* area = window.FindElementById(id);
    if (!area || !area->visible) return;
    arcaneButtonSkin::DrawTextButton(window.x + area->x, window.y + area->y, area->width, area->height,
        label, area->mouseState == WindowMouseState_Hover, active, area->mouseState == WindowMouseState_Press, enabled);
}

static bool Hover(WindowInstance& window, ElementId id)
{
    const auto* area = window.FindElementById(id);
    return area && area->visible && area->mouseState != WindowMouseState_None;
}

static void Icon(const WindowInstance& window, int x, int y, int index, int size = 18)
{
    petVisual::Icon(window.x + x, window.y + y, index, size);
}

// 战斗名牌只横向拉伸无花纹的中段，保留两端圆角、分隔线和星饰。
static void Plaque(const WindowInstance& window, int x, int y, int width, int row)
{
    const std::array<int, 4> source{0, 44, 82, 100}, target{0, 44, width - 18, width};
    for (int part = 0; part < 3; ++part) {
        const render::PngRectangle src{source[part], row * 40, source[part + 1], row * 40 + 40};
        render::DrawPngImage(L"effects/arcane-ui/battle-plaques.png", &src, window.x + x + target[part],
            window.y + y, target[part + 1] - target[part], 40, 0xFFFFFFFFu, 221);
    }
}

static int PetCount(const tactical::RosterMember& member, bool readyOnly)
{
    return static_cast<int>(std::ranges::count_if(member.pets, [readyOnly](const tactical::RosterPet& pet) {
        return pet.rank > 0 && (!readyOnly || pet.ready);
    }));
}

static void Toggle(tactical::RosterMember& member, tactical::RosterPet& pet)
{
    if (pet.rank == 0) {
        if (pet.ready) pet.rank = PetCount(member, false) + 1;
        return;
    }
    for (auto& other : member.pets) if (other.rank > pet.rank) --other.rank;
    pet.rank = 0;
}

// 预设只改本地草稿。先保留已选的优先序，按队序每轮给每位主人分配一只可登场宠。
static bool Preset(tactical::Roster& current, int people)
{
    if (!current.leader || std::ranges::any_of(current.members, [](const auto& m) { return !m.mine; })) return false;
    auto draft = current;
    // 先保留已上阵的佣兵。若宠数不足，再从其余可行组合中选调整最少的一组。
    int best = -1, changes = 6;
    for (int mask = 0; mask < (1 << draft.members.size()); ++mask) {
        int active = 0, available = 0, changed = 0;
        bool includesPlayer = true;
        for (int i = 0; i < static_cast<int>(draft.members.size()); ++i) {
            const auto& member = draft.members[i];
            const bool include = (mask & (1 << i)) != 0;
            if (!member.mercenary && !include) { includesPlayer = false; break; }
            changed += include != member.active;
            if (!include) continue;
            ++active;
            available += std::min(member.capacity,
                static_cast<int>(std::ranges::count(member.pets, true, &tactical::RosterPet::ready)));
        }
        if (includesPlayer && active == people && available >= 6 - people && changed < changes) {
            best = mask;
            changes = changed;
        }
    }
    if (best < 0) return false;
    for (int i = 0; i < static_cast<int>(draft.members.size()); ++i) {
        draft.members[i].active = (best & (1 << i)) != 0;
        draft.members[i].quota = 0;
    }
    int needed = 6 - people;
    for (int round = 0; round < 5 && needed; ++round) {
        for (auto& member : draft.members) {
            if (!needed || !member.active || member.quota >= member.capacity) continue;
            if (PetCount(member, true) <= member.quota) {
                const auto next = std::ranges::find_if(member.pets, [](const auto& pet) { return !pet.rank && pet.ready; });
                if (next == member.pets.end()) continue;
                Toggle(member, *next);
            }
            ++member.quota;
            --needed;
        }
    }
    if (needed) return false;
    current = std::move(draft);
    return true;
}

static std::int32_t Click(WindowInstance& window, ElementId id, std::int32_t events)
{
    if (!(events & MouseFlag_LDownEvent)) return 0;
    auto& session = *window.ownerSession;
    auto& state = session.TacticalProtocol();
    if (id == Close) { window.state |= 0x8000u; return 1; }
    if (state.rosterLoading || state.rosterSaving || session.Tactical().Active()) return 0;
    if (id == Refresh) { (void)tactical::RequestRoster(session); return 1; }
    if (!state.roster) return 0;
    auto& roster = *state.roster;
    if (id == Training) {
        if (roster.dirty) {
            world::AppendChatMessage_44B050(session, L"请先保存编队，再进入连携训练。", 4, 3);
            return 1;
        }
        roster.trainingView = !roster.trainingView;
        return 1;
    }
    if (roster.trainingView) {
        const auto index = static_cast<std::size_t>(id % 10);
        if (id >= Select && id < Select + 5 && index < roster.members.size() && roster.members[index].mine) {
            roster.selected = static_cast<int>(index);
            return 1;
        }
        const auto& selected = roster.members[roster.selected];
        if (id >= LearnMember && id < LearnMember + 5 && index < roster.members.size()) {
            (void)tactical::LearnLink(session, roster.members[index].id, -1);
        } else if (id >= LearnPet && id < LearnPet + 5 && index < selected.pets.size()) {
            (void)tactical::LearnLink(session, selected.id, selected.pets[index].slot);
        }
        return 1;
    }
    if (id == Save) {
        if (!tactical::SaveRoster(session))
            world::AppendChatMessage_44B050(session, L"编队未提交，请核对六席名额和当前连接。", 4, 3);
        return 1;
    }
    if (id == Solo || id == Balanced) {
        if (Preset(roster, id == Solo ? 1 : 3)) roster.dirty = true;
        else
            world::AppendChatMessage_44B050(session, L"预设仅限单人队伍，请检查佣兵数、调教上限和可登场宠物。", 4, 3);
        return 1;
    }
    const int index = static_cast<int>(id % 10);
    if (id >= Pet && id < Pet + 5) {
        auto& member = roster.members[roster.selected];
        if (member.mine && index < static_cast<int>(member.pets.size())) {
            auto& pet = member.pets[index];
            const auto previous = pet.rank;
            Toggle(member, pet);
            roster.dirty = roster.dirty || previous != pet.rank;
        }
        return 1;
    }
    if (index >= static_cast<int>(roster.members.size())) return 0;
    auto& member = roster.members[index];
    if ((id == Active + index && !(member.mine && member.mercenary)) ||
        (id == Fewer + index && (!roster.leader || !member.quota)) ||
        (id == More + index && (!roster.leader || !member.active || member.quota >= member.capacity))) return 0;
    roster.selected = index;
    switch (id - index) {
    case Active:
        if (member.mine && member.mercenary) {
            if (member.active && member.quota && !roster.leader) {
                world::AppendChatMessage_44B050(session, L"请先让队长将该佣兵的宠物名额调为零。", 4, 3);
                break;
            }
            roster.dirty = true;
            member.active = !member.active;
            if (!member.active) member.quota = 0;
        }
        break;
    case Fewer:
        if (roster.leader && member.quota) { --member.quota; roster.dirty = true; }
        break;
    case More:
        if (roster.leader && member.active && member.quota < member.capacity) { ++member.quota; roster.dirty = true; }
        break;
    }
    return 1;
}

static std::int32_t Update(WindowInstance& window, std::int32_t)
{
    auto& session = *window.ownerSession;
    const auto& state = session.TacticalProtocol();
    if (!state.rosterAvailable || session.Tactical().Active() || session.WorldScene().sceneType != 9) {
        window.state |= 0x8000u;
        return 1;
    }
    window.secondaryCount = 1;
    window.dragRects40[0].x = 16;
    window.dragRects40[0].y = 0;
    window.dragRects40[0].width = window.width - 67;
    window.dragRects40[0].height = 29;
    Area(window, Close, window.width - 44, 6, 17, 17, Click);
    const bool editable = !state.rosterLoading && !state.rosterSaving;
    Area(window, Refresh, 400, 374, 78, 26, Click, true, editable);
    const auto* roster = state.roster ? &*state.roster : nullptr;
    const bool training = roster && roster->trainingView;
    const bool available = roster && std::ranges::any_of(roster->members, [](const auto& m) {
        return m.mine && (m.linkLearned >= 0 || std::ranges::any_of(m.pets, [](const auto& pet) { return pet.linkLearned >= 0; }));
    });
    Area(window, Training, 250, 374, 128, 26, Click, available, editable);
    int seats = 0;
    if (roster) for (const auto& member : roster->members)
        if (member.active) seats += 1 + member.quota;
    Area(window, Save, 488, 374, 98, 26, Click, !training, editable && seats > 0 && seats <= 6);
    const bool solo = !training && roster && roster->leader && std::ranges::all_of(roster->members, [](const auto& m) { return m.mine; });
    Area(window, Solo, 22, 374, 104, 26, Click, solo, editable);
    Area(window, Balanced, 134, 374, 104, 26, Click, solo, editable);
    for (int i = 0; i < 5; ++i) {
        const int y = RowTop + i * RowHeight;
        const auto* member = roster && i < static_cast<int>(roster->members.size()) ? &roster->members[i] : nullptr;
        const auto* selected = roster ? &roster->members[roster->selected] : nullptr;
        const auto* pet = selected && i < static_cast<int>(selected->pets.size()) ? &selected->pets[i] : nullptr;
        const auto canLearn = [](int learned, int rank) {
            return learned >= 0 && (learned == 0 ? 2 : learned + 1) <= tactical::LinkRankLimit(rank);
        };
        Area(window, Select + i, 21, y, training ? 176 : 140, 40, Click, member != nullptr,
            editable && member && (!training || member->mine));
        Area(window, Active + i, 162, y + 10, 44, 20, Click, member && !training,
            editable && member && member->mine && member->mercenary);
        Area(window, Fewer + i, 213, y + 10, 23, 20, Click, member && !training,
            editable && member && roster->leader && member->quota > 0);
        Area(window, More + i, 274, y + 10, 23, 20, Click, member && !training,
            editable && member && roster->leader && member->active && member->quota < member->capacity);
        Area(window, Pet + i, 315, y, 272, 40, Click, pet && !training,
            editable && pet && selected->mine && (pet->ready || pet->rank));
        Area(window, LearnMember + i, 199, y + 7, 94, 26, Click,
            training && member && member->mine && member->linkLearned >= 0,
            editable && member && member->mine && canLearn(member->linkLearned, member->linkRank));
        Area(window, LearnPet + i, 485, y + 7, 94, 26, Click, training && pet && pet->linkLearned >= 0,
            editable && pet && selected->mine && canLearn(pet->linkLearned, pet->linkRank));
    }
    return 1;
}

static void MemberCard(WindowInstance& window, const tactical::Roster& roster, int i, bool editable)
{
    const auto& member = roster.members[i];
    const int y = RowTop + i * RowHeight;
    const bool chosen = i == roster.selected;
    const bool hover = Hover(window, Select + i) || Hover(window, Active + i)
        || Hover(window, Fewer + i) || Hover(window, More + i);
    const int ink = chosen || hover ? White : Ink;
    Plaque(window, 21, y, 287, hover ? 1 : chosen ? 2 : member.active ? 0 : 3);
    const auto* player = window.ownerSession->WorldScene().player.get();
    if (!member.mine || member.mercenary || !player ||
        !petVisual::Sprite(player->imageNo, window.x + 25, window.y + y + 3, 31, 34))
        Icon(window, 28, y + 7, member.mercenary ? 1 : 6, 26);
    const auto role = member.missing ? L"缺宠" : member.mercenary ? L"佣兵" : member.mine ? L"本人" : L"队友";
    Text(window, 64, y + 3, 94, 18, member.name, ink);
    Text(window, 64, y + 21, 94, 16, role,
        chosen || hover ? Gold : Muted);
    if (hover) window.ownerSession->UiFrame().hoverText = std::format(L"{}（{}）  宠物名额 {}/{}",
        member.name, role, member.quota, member.capacity);
    if (member.mine && member.mercenary)
        Button(window, Active + i, member.active ? L"上阵" : L"休息", editable, member.active);
    else Text(window, 162, y, 44, 40, member.active ? L"上阵" : L"休息", ink, 12, true);
    Button(window, Fewer + i, L"-", editable && roster.leader && member.quota > 0);
    Text(window, 236, y, 38, 40, std::format(L"{}/{}", member.quota, member.capacity), ink, BodyFont, true);
    Button(window, More + i, L"+", editable && roster.leader && member.active && member.quota < member.capacity);
}

static void PetCard(WindowInstance& window, const tactical::RosterMember& owner, int i, bool editable)
{
    const auto& pet = owner.pets[i];
    const auto ahead = std::ranges::count_if(owner.pets, [&](const auto& other) {
        return other.ready && other.rank > 0 && other.rank < pet.rank;
    });
    const bool first = owner.active && pet.rank && pet.ready && ahead < owner.quota;
    const bool hover = editable && owner.mine && (pet.ready || pet.rank) && Hover(window, Pet + i);
    const int y = RowTop + i * RowHeight;
    Plaque(window, 315, y, 272, hover ? 1 : !pet.ready ? 3 : 0);
    const auto& scene = window.ownerSession->WorldScene();
    bool drawn = false;
    std::wstring detail = std::format(L"第{}栏", pet.slot + 1);
    if (owner.mine && !owner.mercenary && scene.petRecords && pet.slot >= 0 && pet.slot < 5) {
        const auto& local = (*scene.petRecords)[pet.slot];
        if (local.used && (pet.name == local.name6AC.data() || pet.name == local.name6BD.data())) {
            drawn = petVisual::Sprite(local.imageNo6A0, window.x + 319, window.y + y + 4, 32, 32);
            detail = std::format(L"Lv.{}  第{}栏", local.value08, pet.slot + 1);
        }
    }
    if (!drawn) Icon(window, 322, y + 7, 8, 26);
    Text(window, 358, y + 3, 122, 18, pet.name, hover ? White : Ink);
    Text(window, 358, y + 21, 122, 16, detail, hover ? White : Muted);
    if (Hover(window, Pet + i)) window.ownerSession->UiFrame().hoverText = std::format(L"{}  {}", pet.name, detail);
    if (pet.ready && pet.rank && owner.active) {
        // 用同一套名牌标出顺序。缩小后保留左侧编号分隔和右侧星饰。
        const int top = first ? 80 : 120;
        const render::PngRectangle badge{0, top, 100, top + 40};
        render::DrawPngImage(L"effects/arcane-ui/battle-plaques.png", &badge,
            window.x + 488, window.y + y + 7, 82, 26, 0xFFFFFFFFu, 222);
        Text(window, 490, y + 7, 28, 26, std::to_wstring(pet.rank), first ? Gold : Ink, BodyFont, true);
        Text(window, 522, y + 7, 37, 26, first ? L"首发" : L"候补", first ? White : Ink, 12, true);
    } else {
        const auto status = !pet.ready ? (pet.rank ? std::format(L"不可用 · {}", pet.rank) : L"不可出战") :
            pet.rank ? std::format(L"休息 · {}", pet.rank) : pet.reserve ? L"原候补" : L"未选择";
        Text(window, 490, y, 80, 40, status, hover ? White : Muted, 12, true);
    }
}

static void SoloPreview(WindowInstance& window, const tactical::RosterMember& member)
{
    const auto& player = window.ownerSession->WorldScene().player;
    render::DrawPngImage(L"effects/arcane-ui/battle-dial.png", nullptr, window.x + 30,
        window.y + 176, 108, 108, 0xFFFFFFFFu, 222);
    if (!member.mine || member.mercenary || !player ||
        !petVisual::Sprite(player->imageNo, window.x + 50, window.y + 192, 68, 76))
        Icon(window, 68, 214, 6, 32);
    Text(window, 149, 183, 155, 24, member.name, Ink, 10);
    if (member.training >= 0)
        Text(window, 149, 212, 155, 18, std::format(L"调教等级  {}", member.training));
    Text(window, 149, 235, 155, 18, std::format(L"首发宠物  {}/{}",
        std::min(PetCount(member, true), member.quota), member.quota));
    Text(window, 149, 258, 155, 18, member.next > 0 ? std::format(L"调教 {} 级增加名额", member.next) :
        L"已达到携宠上限", Muted);
}

static void FormationSummary(WindowInstance& window, const tactical::Roster& roster)
{
    const int top = RowTop + static_cast<int>(roster.members.size()) * RowHeight + 5;
    const int height = 318 - top;
    if (height < 48) return;
    int people = 0, pets = 0;
    for (const auto& member : roster.members) {
        if (member.active) { ++people; pets += member.quota; }
    }
    nativeMenuSkin::Panel(window.x + 22, window.y + top, 285, height, 0xFFC5A477u, 0xFFFFF0D3u, 222);
    Text(window, 32, top + 3, 264, 22, std::format(L"当前编队  {} 人 {} 宠", people, pets), Ink, 10);
    Text(window, 32, top + 26, 264, 19, L"人物与宠物共占六席。", Muted);
    if (height >= 70)
        Text(window, 32, top + 46, 264, 19, L"选中人物后，可在右侧调整宠物。", Muted);
}

static void TrainingCard(WindowInstance& window, ElementId button, int x, int y, int width, std::wstring_view name,
    int learned, int rank, bool selected, bool editable)
{
    Plaque(window, x, y, width, selected ? 1 : 0);
    const int limit = tactical::LinkRankLimit(rank);
    const int next = learned == 0 ? 2 : learned + 1;
    const auto status = learned < 0 ? L"当前不可训练" : learned == 0 ? std::format(L"未学习 · 上限 {} 人", limit)
        : std::format(L"已学 {} 人 · 可用 {} 人", learned, std::min(limit, learned));
    Text(window, x + 12, y + 2, width - 118, 19, name, selected ? White : Ink);
    Text(window, x + 12, y + 21, width - 118, 17, status, selected ? White : Muted);
    const ElementId row = button >= LearnPet ? Pet + button - LearnPet : Select + button - LearnMember;
    if (Hover(window, button) || Hover(window, row))
        window.ownerSession->UiFrame().hoverText = std::format(L"{}  {}", name, status);
    if (learned < 0) return;
    const bool canLearn = next <= limit;
    const auto label = learned == 4 ? L"已学满" : !canLearn ? L"职阶不足" : std::format(L"学习 {} 人", next);
    Button(window, button, label, editable && canLearn);
}

static void DrawTraining(WindowInstance& window, const tactical::Roster& roster, bool editable)
{
    const auto& selected = roster.members[roster.selected];
    Plaque(window, 21, 35, 566, 2);
    Text(window, 28, 35, 552, 40, L"连携训练     见习 2 人   ·   王宫 3 人   ·   大师 4 人", White, 10, true);
    Text(window, 31, 76, 260, 24, L"人物与佣兵", Ink, 10);
    Text(window, 325, 76, 260, 24, selected.name + L"的随身宠物", Ink, 10);
    for (int i = 0; i < static_cast<int>(roster.members.size()); ++i) {
        const auto& member = roster.members[i];
        TrainingCard(window, LearnMember + i, 21, RowTop + i * RowHeight, 278, member.name,
            member.linkLearned, member.linkRank, i == roster.selected, editable);
    }
    for (int i = 0; i < static_cast<int>(selected.pets.size()); ++i) {
        const auto& pet = selected.pets[i];
        TrainingCard(window, LearnPet + i, 315, RowTop + i * RowHeight, 272, pet.name,
            pet.linkLearned, pet.linkRank, false, editable);
    }
    if (selected.pets.empty()) Text(window, 315, 196, 272, 24, L"暂无随身宠物", Muted, 10, true);
    nativeMenuSkin::Panel(window.x + 22, window.y + 323, 564, 44, 0xFFC5A477u, 0xFFFFF0D3u, 222);
    Text(window, 36, 326, 540, 18, L"点左侧名字切换主人。每位人物和每只宠物都要单独学习，点击即学下一档。");
    Text(window, 36, 345, 540, 18, L"宠物的上限取实际主人职阶。已学高档在职阶不足时保留，战斗中暂不可用。", Muted);
}

static std::int32_t Draw(WindowInstance& window, std::int32_t value)
{
    const auto& state = window.ownerSession->TacticalProtocol();
    const bool editable = !state.rosterLoading && !state.rosterSaving;
    render::ClearTextQueueTail_456D50(4);
    nativeMenuSkin::DrawIvoryFrame(window);
    nativeMenuSkin::DrawClose(window, Close);
    nativeMenuSkin::DrawPanelTitle(window, L"战棋编队");
    Button(window, Refresh, L"刷新", editable);
    if (!state.roster) {
        Text(window, 20, 185, 565, 28, state.rosterLoading ? L"正在读取队伍和随身宠物…" :
            L"暂时没有编队资料，请刷新。", Ink, 10, true);
        render::ClearTextQueueTail_456D50(4);
        return WindowRuntime_DrawDefault(window, value);
    }
    const auto& roster = *state.roster;
    Button(window, Training, roster.trainingView ? L"返回编队" : L"连携训练", editable, roster.trainingView);
    if (roster.trainingView) {
        DrawTraining(window, roster, editable);
        render::ClearTextQueueTail_456D50(4);
        return WindowRuntime_DrawDefault(window, value);
    }
    const auto& selected = roster.members[roster.selected];
    int people = 0, quota = 0;
    for (int i = 0; i < static_cast<int>(roster.members.size()); ++i) {
        const auto& member = roster.members[i];
        if (member.active) { ++people; quota += member.quota; }
        MemberCard(window, roster, i, editable);
    }
    const int assigned = people + quota;
    const bool valid = assigned <= 6;
    Plaque(window, 21, 35, 566, 2);
    Icon(window, 27, 41, 1, 28);
    Text(window, 72, 35, 166, 40, std::format(L"人物 {}    宠位 {}", people, quota), White, 10);
    for (int i = 0; i < 6; ++i) {
        if (i < assigned) Icon(window, 241 + 30 * i, 43, i < people ? 6 : 8, 24);
        else Text(window, 241 + 30 * i, 35, 24, 40, L"○", White, 1, true);
    }
    Text(window, 428, 35, 141, 40, std::format(L"已分配 {}/6", assigned), valid ? White : Gold, 10, true);
    Text(window, 31, 76, 122, 24, L"队伍成员", Ink, 10);
    Text(window, 157, 76, 53, 24, L"出场", Ink, 12, true);
    Text(window, 210, 76, 90, 24, roster.leader ? L"名额 / 上限" : L"队长分配", Ink, 12, true);
    Text(window, 325, 76, 91, 24, L"宠物顺序", Ink, 10);
    if (selected.training >= 0 && roster.members.size() > 1)
        Text(window, 418, 76, 168, 24, selected.next > 0 ?
            std::format(L"调教 {}  ·  下档 {} 级", selected.training, selected.next) :
            std::format(L"调教 {}  ·  已达上限", selected.training), Muted, 12, true);
    else Text(window, 418, 76, 168, 24, selected.name, Muted, 12, true);
    if (roster.members.size() == 1 && selected.mine) SoloPreview(window, selected);
    else FormationSummary(window, roster);
    if (selected.pets.empty()) {
        Icon(window, 435, 166, 8, 32);
        Text(window, 315, 205, 272, 28, selected.mine ? L"未携带宠物" : L"由这位队友自行安排宠物", Muted, 10, true);
    }
    for (int i = 0; i < static_cast<int>(selected.pets.size()); ++i) PetCard(window, selected, i, editable);

    nativeMenuSkin::Panel(window.x + 22, window.y + 323, 564, 44, 0xFFC5A477u, 0xFFFFF0D3u, 222);
    Icon(window, 32, 333, 7, 24);
    Text(window, 66, 326, 514, 18, selected.mine ?
        L"按顺序点选宠物，再点一次移除。超过名额的宠物会列入候补。" : L"队友自行安排宠物顺序，宠物名额由队长分配。", Ink);
    std::wstring tip = L"出战、待命和已选的候补宠物都可在战中增派。";
    if (!valid) tip = L"已超过六席，请减少宠物名额或让佣兵休息。";
    else if (!selected.active) tip = L"佣兵休息时，名下宠物保留顺序，暂不上阵。";
    else if (selected.missing) tip = std::format(L"原名单中有 {} 只宠物已不在身边，请重新确认首发顺序。", selected.missing);
    else if (Hover(window, Refresh)) tip = L"刷新会放弃未保存的编队修改。";
    else if (selected.mine && PetCount(selected, true) < selected.quota) tip = L"当前人物可首发的宠物少于分配名额。";
    else if (people == 1) tip = L"仅有一人上阵时，人物倒地即战败。";
    Text(window, 66, 345, 514, 18, tip, valid && !selected.missing ? Muted : 6);
    Button(window, Solo, L"1人5宠", editable);
    Button(window, Balanced, L"3人3宠", editable);
    Button(window, Save, state.rosterSaving ? L"保存中" : L"保存编队", valid && editable, valid && editable);
    render::ClearTextQueueTail_456D50(4);
    return WindowRuntime_DrawDefault(window, value);
}

static void Release(WindowInstance& window)
{
    window.ownerSession->TacticalProtocol().roster.reset();
    WindowRuntime_ReleaseDefault(window);
}

} // namespace rosterWindow

WindowPrototype gWindowPrototypeTacticalRoster{4, 4, 40, 65, 620, 416, 0x80000080u, 0, nullptr,
    &rosterWindow::Update, &rosterWindow::Draw, &rosterWindow::Release};
