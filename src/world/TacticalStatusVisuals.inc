// UTF-8。特效使用战场画布，不改变角色动画时钟。坐标以实际脚点为原点。
bool HasBattleStatus(const Unit& unit, int kind)
{
    return std::ranges::any_of(unit.effects, [kind](const auto& e) { return e.kind == kind && e.turns != 0; });
}

void DrawAilmentAura(const Viewport& board, ViewPoint at, const Unit& unit, float zoom,
    std::uint64_t now, const ActorPose& actor, bool aiming)
{
    if (!unit.unifiedStatus || actor.flightPosition) return;
    const auto& options = PresentationOptions();
    const bool animate = !options.reducedMotion && !options.lowEffects;
    const float z = std::clamp(zoom, 0.55f, 2.0f);
    const float height = 48.0f + 10.0f * std::clamp(unit.size - 1, 0, 3);
    const auto pt = [&](float x, float y) { return at + ViewPoint{x * z, y * z}; };
    const float t = animate ? static_cast<float>((now + unit.id * 173u) % 1600u) / 1600.0f : 0.20f;
    constexpr float tau = 2.0f * std::numbers::pi_v<float>;
    std::vector<CanvasShape> sprites;
    const auto gem = [&](ViewPoint center, float rx, float ry, std::uint32_t color) {
        auto shape = ShapeStyle(CanvasShapeType::Path, color);
        AddDiamond(shape, center, rx*z, ry*z);
        sprites.push_back(std::move(shape));
    };
    if (HasBattleStatus(unit, 12)) {
        if (!animate) {
            gem(pt(-12,-7), 3, 5, 0xffc681ffu);
        } else {
            // 三层半透明烟团，分开上浮；外沿比中心更淡。
            for (int i = 0; i < 5; ++i) {
                const float life = std::fmod(t + i * 0.2f, 1.0f);
                const float wave = std::sin(life * std::numbers::pi_v<float>);
                const float x = (i - 2) * 5.0f + 3.0f * std::sin((t + i * .36f) * tau);
                const auto center = pt(x, -3.0f - life * 25.0f);
                for (int layer = 0; layer < 3; ++layer) {
                    const auto alpha = static_cast<std::uint32_t>((15 + layer * 11) * wave);
                    const float r = (6.0f + 6.0f * life - layer * 2.3f) * z;
                    auto cloud = ShapeStyle(CanvasShapeType::Path, (alpha << 24) | (layer == 2 ? 0xe19bffu : 0xa342edu));
                    const auto edge = [&](int k) {
                        return center + ViewPoint{std::cos(tau*k/12) * r, std::sin(tau*k/12) * r * .73f};
                    };
                    for (int k = 0; k < 12; ++k) AddTriangle(cloud, center, edge(k), edge(k+1));
                    sprites.push_back(std::move(cloud));
                }
                if (i % 2 == 0 && wave > .5f) gem(center, 1.3f, 2.2f, 0xbaf1caffu);
            }
        }
    }
    if (HasBattleStatus(unit, 0)) {
        const auto cap = pt(0,-height-4);
        auto shell = ShapeStyle(CanvasShapeType::Path, 0x4040c7ffu);
        for (int sign : {-1,1}) {
            const auto edge = pt(18.0f*sign,-height*.58f), foot = pt(13.0f*sign,-3);
            AddTriangle(shell, cap, edge, at);
            AddTriangle(shell, edge, foot, at);
            AddLine(sprites, cap, edge, 0xD7daffffu, 2);
            AddLine(sprites, edge, foot, 0xBD74eaffu, 2);
            AddLine(sprites, edge, pt(0,-height*.36f), 0x87daffffu);
        }
        sprites.push_back(std::move(shell));
        gem(pt(-12,-height*.72f), 2.3f, 4.0f+std::sin(t*tau), 0xeaffffffu);
    } else if (HasBattleStatus(unit, 2) || unit.skipTurns) {
        for (int i = 0; i < 3; ++i) {
            const float a = (t + i / 3.0f) * tau;
            const auto p = pt(std::cos(a)*15, -height-5 + std::sin(a)*4);
            gem(p, 2, 5, 0xffffbf37u);
            gem(p, 5, 1.8f, 0xffffea80u);
            gem(p, 1.4f, 1.4f, 0xffffffffu);
        }
        if (aiming && !unit.skipTurns) BoardText(board, pt(17,-height-6), L"命中必暴", 4);
    } else if (HasBattleStatus(unit, 13)) {
        const float bob = 2 * std::sin(t*tau);
        BoardText(board, pt(6,-height-3+bob), L"z", 5);
        BoardText(board, pt(15,-height-14-bob), L"Z", 5, 16);
    } else if (HasBattleStatus(unit, 16) && !HasBattleStatus(unit,14)) {
        BoardText(board, pt(10*std::cos(t*tau)-4,-height-12+3*std::sin(t*tau)), L"?", 4, 16);
    } else if (unit.taunt > 0) {
        AddLine(sprites,pt(14,-height+3),pt(14,-height-10),0xffe4c89du,2);
        auto flag = ShapeStyle(CanvasShapeType::Path,0xffee5843u);
        AddTriangle(flag,pt(14,-height-10),pt(24,-height-7),pt(14,-height-3));
        sprites.push_back(std::move(flag));
    }
    if (HasBattleStatus(unit, 1)) {
        AddLine(sprites,pt(12,-27),pt(20,-19),0xfff94e36u,3);
        AddLine(sprites,pt(12,-19),pt(20,-27),0xffff9b76u,3);
        AddRing(sprites,pt(16,-28),3*z,3*z,0xfff98a61u);
    }
    if (HasBattleStatus(unit, 11)) AddRing(sprites,pt(0,-4),19*z,6*z,0xd78987ffu,true);
    if (std::ranges::any_of(unit.statusExtras, [](const auto& e){return e.kind == 29;})) {
        for (int i=-2; i<=2; ++i) AddRing(sprites,pt(i*6.0f,-4),4*z,2.5f*z,0xffc59d73u);
    }
    if (unit.darkness) AddLine(sprites,pt(-8,-height*.78f),pt(8,-height*.78f),0xe51b163cu,4);
    if (HasBattleStatus(unit, 17)) {
        gem(pt(-17,-30), 4, 7, 0xffe8d2a0u);
        AddLine(sprites,pt(-21,-28),pt(-13,-32),0xff44385bu,2);
    }
    if (animate && actor.stone && !actor.stone->active && now >= actor.stone->changedAt) {
        const float fall = static_cast<float>(now - actor.stone->changedAt) / 200.0f;
        if (fall < 1) for (int i = 0; i < 7; ++i)
            gem(pt((i-3)*(3+4*fall), -(1-fall*fall)*(12+(i*17)%32)), 2, 3, 0xe1beb6adu);
    }
    QueueCanvas(board, 11, sprites);
}

std::wstring StatusFeedback(const StatusNotice& note)
{
    switch (note.kind) {
    case 1: return L"毒 -" + std::to_wstring(note.amount);
    case 2: return L"净化 ×" + std::to_wstring(note.amount);
    case 3: return L"破冰";
    case 4: return L"保护";
    case 5: return L"免疫";
    case 6: return L"抵抗";
    case 7: return L"苏醒";
    case 8: return L"碎石";
    case 9: return L"中毒";
    case 10: return L"屏障阻挡";
    case 12: return L"异常已解除";
    default: return {};
    }
}

void DrawStatusFeedback(const Viewport& board, ViewPoint at, const ActorPose& actor, const ViewPlayback& play,
    std::vector<ControlBounds>& occupied, bool retainResult, float zoom)
{
    if (!play.after.action || play.after.action->statusNotices.empty()) return;
    const int elapsed = play.elapsed - ResultTime(play, actor.unit->id);
    if (elapsed < 0 || (elapsed > 950 && !retainResult)) return;
    const bool simple = PresentationOptions().reducedMotion || PresentationOptions().lowEffects;
    for (const auto& note : play.after.action->statusNotices) {
        if (note.unit != actor.unit->id) continue;
        const auto label = StatusFeedback(note);
        if (label.empty()) continue;
        auto text = actor;
        text.impact = elapsed;
        text.acidFeedback = label;
        text.acidFeedbackElapsed = 0;
        const bool poison = note.kind == 1 || note.kind == 9;
        DrawImpactText(board, at, text, occupied, true, poison ? 6 : note.kind == 2 ? 5 : 4);
        if (simple || elapsed > 460) continue;
        const float p = elapsed / 460.0f;
        std::vector<CanvasShape> shapes;
        if (note.kind == 2) {
            const auto center = at + ViewPoint{0,-50*zoom*p};
            AddRing(shapes,center,(15+6*std::sin(p*3.14f))*zoom,6*zoom,0xb985fff2u);
            AddRing(shapes,center+ViewPoint{0,3*zoom},14*zoom,4*zoom,0xd7e9ffffu);
        }
        if (note.kind == 2 || note.kind == 3 || poison || note.kind == 7) {
            const auto color = poison ? 0xe2db91ffu : 0xe8cbffffu;
            auto sparks = ShapeStyle(CanvasShapeType::Path,color);
            for (int i = 0; i < 6; ++i) {
                const float dx = (i - 2.5f) * (3 + p * 5);
                const float dy = (poison ? 5 : 16) + p * (16 + (i*13)%24);
                AddDiamond(sparks, at + ViewPoint{dx*zoom,-dy*zoom}, 2*zoom, (3-p)*zoom);
            }
            shapes.push_back(std::move(sparks));
        }
        QueueCanvas(board, 12, shapes);
    }
}
