#pragma once

#include <array>
#include <cstdint>

namespace cg::character_select {

// 原 0x0055C354。Face 固定对应页和格，旧客户端占位图仍供未配置时使用。
inline constexpr std::array<std::int32_t, 42> kCreationGraphic55C354 {{
    240000, 240100, 240200, 240300, 240400, 240500, 240600,
    240700, 240800, 240900, 241000, 241100, 241200, 241300,
    241400, 241500, 241600, 241700, 241800, 241900, 242000,
    242100, 242200, 242300, 242400, 242500, 242600, 242700,
    205000, 205100, 205200, 205300, 205400, 205500, 270000,
    205700, 205800, 205900, 270100, 206100, 206200, 206300,
}};

inline int FindCharacterPosition(std::int32_t face)
{
    // 第三页仅第 1～7、11 格有对应角色。
    for (int i = 0; i < static_cast<int>(kCreationGraphic55C354.size()); ++i) {
        if ((i < 28 + 7 || i == 28 + 10) && kCreationGraphic55C354[i] == face) {
            return i;
        }
    }
    return -1;
}

struct CharacterAppearance {
    std::array<std::int32_t, 4> base {};
    std::array<std::int32_t, 4> classicBase {};
    bool creatable = false;

    std::int32_t Motion(bool classic, int variant) const
    {
        return classic && classicBase[0] != 0 ? classicBase[variant] : base[variant];
    }
};

struct CharacterCatalog {
    // 缺段保留原逻辑。空列表仍启用配置，所有新建入口关闭。
    bool configured = false;
    std::array<CharacterAppearance, kCreationGraphic55C354.size()> entries {};

    static int LastPage(std::uint8_t puk) { return puk >= 8 ? 2 : (puk >= 5 ? 1 : 0); }

    int FirstOnPage(int page) const
    {
        for (int slot = 0; slot < 14; ++slot) {
            if (entries[14 * page + slot].creatable) return slot;
        }
        return -1;
    }

    int FirstPage(std::uint8_t puk) const
    {
        for (int page = 0; page <= LastPage(puk); ++page) {
            if (FirstOnPage(page) >= 0) return page;
        }
        return -1;
    }
};

const CharacterCatalog& GetCharacterCatalog();

} // namespace cg::character_select
