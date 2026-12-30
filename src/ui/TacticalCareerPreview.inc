// 预览和发包都调用同一套选格检查。最终路径、受击名单和位移以服务端回执为准。
int CraftOffset(int origin, int dx, int dy)
{
    const auto [x,y] = Grid(origin);
    return x+dx < 0 || x+dx >= kBoardWidth || y+dy < 0 || y+dy >= kBoardWidth
        ? -1 : (y+dy)*kBoardWidth + x+dx;
}

int CraftDistanceSquared(int from, int to)
{
    const auto [x,y] = Difference(from,to);
    return x*x + y*y;
}

struct CraftBoard {
    const Snapshot& state;
    const Unit& actor;
    const Skill& skill;
    const NewCraftProfile& profile;
    std::array<const Unit*, kBoardCells> occupied{};
    std::optional<Paths> paths;
    int limit;

    CraftBoard(const Snapshot& current, const Unit& source, const Skill& entry)
        : state(current), actor(source), skill(entry), profile(NewCraft(entry.tech)),
          limit(CraftTargetLimit(entry.tech,entry.level))
    {
        for (const auto& member : state.units) {
            if (!EligibleRecipient(member,false)) continue;
            if (member.size == 1 && ValidCell(member.cell)) occupied[member.cell] = &member;
            else {
                const auto footprint = Footprint(member);
                for (int cell=0; cell<kBoardCells; ++cell)
                    if (footprint.test(cell)) occupied[cell] = &member;
            }
        }
        if (profile.landing && skill.tech != 97101 && skill.tech != 97102 && skill.tech != 97104)
            paths = FindPaths(state,actor,std::min(state.movement,skill.range),state.ground && state.ground->passAllies);
        if (HasCraftStep(skill.tech) && profile.step != CraftStep::Follow)
            paths = FindPaths(state,actor,std::min(state.movement,CraftStepRange(skill.tech,skill.level)),
                state.ground && state.ground->passAllies);
    }

    bool Clear(int cell, bool checkUnits) const
    {
        return ValidCell(cell) && !state.blocked.test(cell) &&
            (!checkUnits || !occupied[cell] || occupied[cell] == &actor);
    }

    bool Cross(int from, int to, bool checkUnits) const
    {
        if (!Clear(to,false)) return false;
        const auto [dx,dy] = Difference(from,to);
        return !dx || !dy || (Clear(CraftOffset(from,dx,0),checkUnits) && Clear(CraftOffset(from,0,dy),checkUnits));
    }

    bool Charge(Highlight& result, int center, int dx, int dy, int distance) const
    {
        if (distance < 2 || actor.size != 1 || CraftOffset(actor.cell,dx*distance,dy*distance) != center) return false;
        std::bitset<kBoardCells> reserved;
        int hits = 0;
        result.path = {actor.cell};
        for (int n=1;n<=distance;++n) {
            const int cell = CraftOffset(actor.cell,dx*n,dy*n);
            if (!Cross(result.path.back(),cell,true)) return false;
            result.path.push_back(cell);
            result.area.set(cell);
            const auto* victim = occupied[cell];
            if (!victim) continue;
            if (victim->enemy == actor.enemy || victim->size != 1 || victim->pushImmune || hits >= limit) return false;
            const int prefer = hits%2 ? -1 : 1;
            int destination = -1;
            for (int side : {prefer,-prefer}) {
                const int pushed = CraftOffset(cell,dy*side,-dx*side);
                if (Clear(pushed,true) && !occupied[pushed] && !reserved.test(pushed)
                    && Cross(cell,pushed,true)) { destination = pushed; break; }
            }
            if (destination < 0) return false;
            reserved.set(destination);
            result.affected.set(cell);
            ++hits;
        }
        result.craftCore = reserved;
        return hits > 0;
    }

    bool Landing(Highlight& result, int center, int distance) const
    {
        if (!distance || distance > state.movement || !Clear(center,true)) return false;
        if (skill.tech == 97101 || skill.tech == 97104) {
            if (skill.tech == 97101 && distance < 2) return false;
            const auto [x,y] = Difference(actor.cell,center);
            result.path = {actor.cell};
            for (int step=1; step<=distance; ++step) {
                const auto offset = [&](int delta) {
                    return (delta < 0 ? -1 : 1)*((std::abs(delta)*step+distance/2)/distance);
                };
                const int next = CraftOffset(actor.cell,offset(x),offset(y));
                if (!Cross(result.path.back(),next,false)) return false;
                result.path.push_back(next);
            }
        } else if (skill.tech != 97102) {
            if (!paths || paths->distance[center] < 1) return false;
            result.path = paths->path(center);
            if (result.path.empty()) return false;
            if (skill.tech == 97112 && std::ranges::none_of(state.units,[&](const Unit& member) {
                return member.id != actor.id && member.enemy == actor.enemy && EligibleRecipient(member,false)
                    && FootprintDistance(center,actor.size,member.cell,member.size) == 1;
            })) return false;
        }
        return true;
    }

    bool Step(int center, int end) const
    {
        if (!HasCraftStep(skill.tech) || !ValidCell(end)) return false;
        const int steps = Distance(Difference(actor.cell,end));
        if (!steps || steps > state.movement || steps > CraftStepRange(skill.tech,skill.level)) return false;
        if (profile.step == CraftStep::Follow)
            return end == center && occupied[end] && occupied[end]->size == 1;
        if (!paths || paths->distance[end] < 1) return false;
        const auto [dx,dy] = kDirections[Direction(Difference(actor.cell,center))];
        if (profile.step == CraftStep::Side) return end == CraftOffset(actor.cell,dy*steps,-dx*steps)
            || end == CraftOffset(actor.cell,-dy*steps,dx*steps);
        return profile.step == CraftStep::Free || end == CraftOffset(actor.cell,-dx*steps,-dy*steps);
    }

    bool Build(int target, Highlight& result) const
    {
        const Unit* anchor = nullptr;
        int center = target;
        if (skill.aim != Aim::Ground) {
            anchor = FindUnit(state,target);
            if (!anchor || !EligibleRecipient(*anchor,false) || !ValidCell(anchor->cell)
                || ((anchor->enemy != actor.enemy) != (skill.aim == Aim::Enemy))
                || !SelectableSkillRecipient(skill.command,actor,*anchor)
                || FootprintDistance(actor.cell,actor.size,anchor->cell,anchor->size) > skill.range) return false;
            center = anchor->cell;
            if (anchor->size > 1) {
                for (int cell=0;cell<kBoardCells;++cell)
                    if (occupied[cell] == anchor && CraftDistanceSquared(actor.cell,cell) < CraftDistanceSquared(actor.cell,center))
                        center = cell;
            }
            result.targetUnit = target;
            result.targetCells = Footprint(*anchor);
            if (skill.aim == Aim::Ally && profile.aim != CraftAim::Self && skill.tech != kPurifyTech) result.craftSupport.set(target);
        } else if (!ValidCell(center) || Distance(Difference(actor.cell,center)) > skill.range) return false;
        const auto [dx,dy] = kDirections[Direction(Difference(actor.cell,center))];
        const int distance = Distance(Difference(actor.cell,center));
        result.originCell = actor.cell;
        result.areaCenter = center;
        result.ground = skill.aim == Aim::Ground;
        result.centeredOnUnit = !result.ground;
        if (skill.tech == kPurifyTech) {
            // 王宫起，健康友方也能作为圆心。仅圈内可净化者获得预览和高亮。
            result.area = TacticalAreaCells(skill.area,actor.cell,center,skill.range);
            result.circleRadius = TacticalCircleRadius(skill.area,0);
            result.centeredOnUnit = skill.area.shape == Shape::Circle;
            for (const auto& member : state.units) {
                if (member.enemy != actor.enemy || !CanCleanse(member)) continue;
                const auto cells = Footprint(member);
                if (member.id != target && (!result.centeredOnUnit || (result.area & cells).none())) continue;
                result.craftSupport.set(member.id);
                result.affected |= cells;
            }
            return result.affected.any();
        }
        if (profile.landing && !Landing(result,center,distance)) return false;
        if (profile.pattern == CraftPattern::Charge) return Charge(result,center,dx,dy,distance);
        std::array<int,kBoardCells> sides{};
        const int span = profile.pattern == CraftPattern::Circle ? skill.area.diameter : profile.span;
        const int radius = span/2;
        if (profile.pattern == CraftPattern::Pierce) {
            result.area = TacticalAreaCells(skill.area, actor.cell, center, skill.range);
            if (!result.area.test(center)) return false;
        } else if (profile.pattern == CraftPattern::Row || profile.pattern == CraftPattern::Wings) {
            result.area.set(center);
            const bool wings = profile.pattern == CraftPattern::Wings;
            for (int side : {-1,1}) for (int n=1;n<=(wings ? 1 : radius);++n) {
                const int base = CraftOffset(center,dy*side*n,-dx*side*n);
                if (!ValidCell(base)) continue;
                result.area.set(base);
                sides[base] = side;
                const int wingCell = CraftOffset(base,dx,dy);
                if (wings && ValidCell(wingCell)) {
                    result.area.set(wingCell);
                    sides[wingCell] = side;
                }
            }
        } else {
            const bool circle = profile.pattern == CraftPattern::Circle;
            if (circle) result.circleRadius = TacticalCircleRadius(skill.area);
            for (int y=-radius; y<=radius; ++y) for (int x=-radius; x<=radius; ++x) {
                if (circle && !CircleContainsOffset(span,x,y,skill.area.extended)) continue;
                const int cell = CraftOffset(center,x,y);
                if (!ValidCell(cell)) continue;
                result.area.set(cell);
                if (skill.tech == 97101 && std::max(std::abs(x),std::abs(y)) <= 1) result.craftCore.set(cell);
            }
        }
        // 单位只计一次。主目标优先，其余按最近占格的距离、格号、战位排序。
        std::vector<std::tuple<int,int,int,int>> candidates;
        const int origin = profile.pattern == CraftPattern::Pierce ? actor.cell : center;
        for (const auto& enemy : state.units) {
            if (!EligibleRecipient(enemy,false) || enemy.enemy == actor.enemy) continue;
            if (&enemy == anchor) {
                candidates.emplace_back(-1,center,enemy.id,0);
                continue;
            }
            const auto overlap = Footprint(enemy) & result.area;
            if (overlap.none()) continue;
            int nearest = -1;
            if (enemy.size == 1) nearest = enemy.cell;
            else for (int cell=0;cell<kBoardCells;++cell)
                if (overlap.test(cell) && (nearest < 0 || CraftDistanceSquared(origin,cell) < CraftDistanceSquared(origin,nearest)))
                    nearest = cell;
            if (ValidCell(nearest)) candidates.emplace_back(CraftDistanceSquared(origin,nearest),nearest,enemy.id,sides[nearest]);
        }
        std::ranges::sort(candidates);
        std::array<bool,3> used{};
        int count = 0;
        for (const auto& candidate : candidates) {
            const int side = std::get<3>(candidate);
            if ((skill.tech == 97103 || skill.tech == 97123) && side && std::exchange(used[side+1],true)) continue;
            if (!count) result.firstStrikeCell = std::get<1>(candidate);
            result.affected |= Footprint(*FindUnit(state,std::get<2>(candidate)));
            if (++count == limit) break;
        }
        return count > 0;
    }

    void MarkSupport(Highlight& result) const
    {
        const bool advanced = skill.level >= 3;
        if (skill.tech == 97125 || (skill.tech == 97132 && advanced)
            || (skill.tech == 97115 && actor.dualForm == 2)) result.craftSupport.set(actor.id);
        if (skill.tech != 97104 && !(advanced && (skill.tech == 97112 || skill.tech == 97116))) return;
        // 附带增益以落点为准。生命比例相同时按距离、战位号稳定排列。
        struct Candidate { const Unit* unit; int distance; };
        std::vector<Candidate> allies;
        for (const auto& member : state.units) {
            if (member.id == actor.id || member.enemy != actor.enemy || member.maxHp <= 0
                || !EligibleRecipient(member,false)) continue;
            const auto inside = Footprint(member) & result.area;
            if (inside.none()) continue;
            int distance = kBoardCells;
            for (int cell = 0; cell < kBoardCells; ++cell)
                if (inside.test(cell)) distance = std::min(distance,CraftDistanceSquared(result.areaCenter,cell));
            allies.push_back({&member,distance});
        }
        std::ranges::sort(allies, [](const Candidate& a, const Candidate& b) {
            const auto left = std::int64_t{a.unit->hp} * b.unit->maxHp;
            const auto right = std::int64_t{b.unit->hp} * a.unit->maxHp;
            return left != right ? left < right : std::pair{a.distance,a.unit->id} < std::pair{b.distance,b.unit->id};
        });
        const std::size_t capacity = skill.tech == 97104 && advanced ? 2 : 1;
        for (std::size_t i=0; i<std::min(capacity,allies.size()); ++i) result.craftSupport.set(allies[i].unit->id);
    }

    bool HasTarget() const
    {
        if (skill.aim != Aim::Ground) {
            for (const auto& unit : state.units) {
                Highlight probe;
                if (Build(unit.id,probe)) return true;
            }
        } else {
            for (int cell=0; cell<kBoardCells; ++cell) {
                if (Distance(Difference(actor.cell,cell)) > skill.range) continue;
                Highlight probe;
                if (Build(cell,probe)) return true;
            }
        }
        return false;
    }
};

int HighlightNewCraft(Highlight& h, const Snapshot& state, const Unit& actor, const Skill& skill,
    int hover, int preferred, int stepTarget, bool targetOnly)
{
    h = {};
    const CraftBoard board(state,actor,skill);
    const bool ground = skill.aim == Aim::Ground;
    const bool stepping = stepTarget >= 0;
    const auto* pointed = ValidCell(hover) ? board.occupied[hover] : nullptr;
    int target = stepping ? stepTarget : ground ? hover : pointed ? pointed->id : -1;
    if (!ground && !stepping && preferred >= 0 && target != preferred) target = -1;
    const bool fixed = board.profile.aim == CraftAim::Self && !stepping;
    const bool valid = board.Build(fixed ? actor.id : target,h);
    if (!valid) h = {};
    else if (!targetOnly) {
        h.guaranteed = h.affected;
        board.MarkSupport(h);
    }
    if (stepping) {
        if (!valid || !HasCraftStep(skill.tech)) return -1;
        h.ground = true;
        h.movement.set(actor.cell);
        for (int end=0; end<kBoardCells; ++end)
            if (board.Step(h.areaCenter,end)) h.movement.set(end);
        if (!ValidCell(hover) || !h.movement.test(hover)) return -1;
        h.hoverCell = hover;
        if (board.paths && hover != actor.cell) h.path = board.paths->path(hover);
        return hover;
    }
    h.ground = ground;
    if (skill.tech == kPurifyTech) h.friendly = true;
    h.originCell = actor.cell;
    if (!targetOnly) {
        if (ground) {
            for (int cell=0; cell<kBoardCells; ++cell) {
                if (Distance(Difference(actor.cell,cell)) > skill.range) continue;
                if (!board.profile.landing && board.profile.pattern != CraftPattern::Pierce) h.range.set(cell);
                else {
                    Highlight candidate;
                    if (board.Build(cell,candidate)) h.range.set(cell);
                }
            }
        } else {
            for (const auto& member : state.units) {
                Highlight candidate;
                if (board.Build(member.id,candidate)) h.range |= Footprint(member);
            }
        }
    }
    if (!valid || (fixed && target != actor.id)) return -1;
    h.hoverCell = hover;
    return target;
}
