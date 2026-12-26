#pragma once
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
namespace cg::session { class ClientSession; }
namespace cg::arcane {
struct Crystal {
    std::string id;
    int itemTemplate=0, slot=-1, school=-1;
    std::uint64_t lease=0;
    std::wstring name, description;
    int minimumGrade=1,itemLevel=1,exclusiveGroup=0;
    bool craftable=true,enabled=true;
    int durability=200,maxDurability=200;
    std::array<int,7> repairCost{};
    std::array<int,7> cost{};
    std::array<int,7> points{};
    bool matchesCraftFilter(int filterSchool) const {
        return enabled&&craftable&&(filterSchool==-1||school==filterSchool);
    }
};
struct Socket { int status=0,grade=1; std::array<int,7> upgradeCost{},openCost{}; std::optional<Crystal> crystal; };
struct Modifiers {
    std::array<int,6> percent{};
    int magicResistance=0,movement=0;
    int hit=0,evasion=0,critical=0;
    std::array<int,10> statusResistances{};
};
struct Spell {
    int tech=0,school=-1;
    std::wstring name;
    std::array<int,7> required{};
    bool available=false;
    int mp=-1,cast=-1,diameter=-1; // 旧目录没有施法数据，不能当成零消耗或瞬发。
    std::wstring area,effect;
};
struct Preview {
    int socket=-1,target=-1,grade=1;
    std::string kind="equip";
    std::array<int,7> cost{};
    Modifiers modifiers;
    std::vector<int> unlocks,loses;
};
struct MpCapacity {
    bool native=false;
    int base=0, maximum=0;
    std::array<int,7> parts{}, gains{};
};
struct Snapshot {
    std::uint64_t session=0, revision=0;
    std::uint32_t catalog=0;
    bool initialized=false,pending=false,battle=false;
    int openMask=0,crystalRules=1,equipmentRules=0,durabilityRules=0;
    bool definitionsCached=false;
    int variantUnlocks=-1; // 每次快照单独下发。位 0 为范围，位 1 为机功，-1 表示未知。
    int maxItemLevel=5,maxSocketGrade=3;
    std::optional<MpCapacity> mpCapacity; // 老服未下发时不在本地猜测孔位收益。
    bool professionRules=false,workshopAvailable=false;
    int activationRules=0,starterCount=0;
    std::array<int,7> materials{};
    std::optional<std::array<int,7>> fragmentBalance; // materials 已含余额，差值才是随身碎片。
    Modifiers modifiers;
    std::string profile,error;
    std::array<Socket,7> sockets;
    std::array<int,7> required{};
    std::vector<std::vector<int>> chains;
    std::vector<Crystal> bag,exchange;
    std::vector<Spell> spells;
    std::optional<Preview> preview;
    std::uint64_t lastAwardRevision=0; // 本会话已提示的入账修订，不随账本回读回退。
};
struct CrystalDrag {
    int slot=-1,page=-1,itemTemplate=0,inventorySlot=-1;
    std::uint64_t lease=0;
    std::string identity;
};
struct RepairTarget {
    const Crystal* item=nullptr;
    int socket=-1; // -1 为随身背包；同模板以实例身份区分。
};
struct SpellGuideFilter {
    enum class Status : std::uint8_t { All, Unlocked, Locked };
    std::int8_t school=-1; // -1 表示全部属性，与工房的制作属性分开。
    Status status=Status::All;
};
struct State {
    std::optional<Snapshot> snapshot;
    bool initialSyncSent=false,busy=false,waitingPreview=false,openRequested=false;
    bool workshopPreviewRequested=false; // 只保留最近一次选择，上一条预览返回后再发送。
    std::uint64_t requestedAt=0,inventoryChangedAt=0,nextSyncAt=0;
    bool inventoryDirty=false,forceFullSync=false,activationRequested=false;
    // 仅存储失败或修订冲突可触发有条件的版本回退。普通同步保持单调。
    enum class RevisionRead { none, needed, requested, pending };
    RevisionRead revisionRead=RevisionRead::none;
    std::string request,confirmPayload,confirmCommand="ArApply";
    std::wstring feedback;
    int socket=0,bagPage=0;
    int tab=0,school=-1,selectedTemplate=-1; // 工房属性 -1 表示全部。
    std::string selectedCrystal;
    bool workshop=false,showGuide=false;
    SpellGuideFilter guideFilter;
    int detailScroll=0,selectedSpell=-1;
    std::optional<CrystalDrag> drag;
};
bool AcceptState(session::ClientSession&, std::string_view);
void AcceptWear(session::ClientSession&, std::string_view);
std::vector<RepairTarget> RepairItems(const Snapshot&);
bool PreviewRepair(session::ClientSession&);
const Crystal* InventoryCrystal(session::ClientSession&, int sourceSlot);
std::wstring DurabilityText(const Crystal&);
bool Request(session::ClientSession&, bool open);
bool Activate(session::ClientSession&);
bool Change(session::ClientSession&, bool remove);
bool PreviewBuy(session::ClientSession&);
bool PreviewUpgrade(session::ClientSession&);
bool PreviewUnlock(session::ClientSession&);
void RememberCrystalDrag(session::ClientSession&, int sourceSlot);
bool DropCrystal(session::ClientSession&, int socket, int sourceSlot);
std::wstring EquipRestriction(const Snapshot&, const Crystal&, int socket);
bool CanConfirmWorkshop(const State& state);
bool ConfirmChange(session::ClientSession&);
std::wstring ModifiersText(const Modifiers&);
void ObserveTimeout(session::ClientSession&);
void MarkInventoryDirty(session::ClientSession&);
bool CanOperate(session::ClientSession&);
std::wstring ErrorText(std::string_view code);
} // namespace cg::arcane
