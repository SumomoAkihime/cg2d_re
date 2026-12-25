#pragma once

#include <cstddef>
#include <cstdint>

namespace cg::resource {

struct GraphicInfo;

// R04：调用者提供至少八个源字节；只比较 PNG 固定签名。
bool IsPngGraphicData(const std::uint8_t* source) noexcept;

// 对应原 Graphic::readGraphicData@0x52D5C0；证据见 doc/cg2d_graphic_decode.md。
// R04 PNG 扩展：lengthOut 入参为真实图号，取 Info 宽高／长度并原样转交载荷；
// paletteLengthOut 写零；非 PNG 仍按下述原 RD 合同处理。
// 仅暴露已还原的核心函数，不声明原类或目标描述符的完整布局。
//
// destination 指向存活且正确对齐的原生 uint8_t* 槽，只读取槽中的目标地址。
// 目标地址为空时不读取 source；否则先识别 PNG，非 PNG 依次检查 source[0]、source[1] 是否为 RD。
// 上述失败返回 nullptr，不写目标数据和四个数值输出；成功返回最初的目标地址。
//
// 调用者保证各路径实际访问的源字节、目标字节和四个 uint32_t 输出对象有效；
// 指针运算必须位于对应数组内或恰好越过末尾，数值输出须存活且正确对齐。
// 不额外要求这些对象两两不重叠；保留原取样、字节读写和输出发布顺序。
// 调用期间不被并发修改；不以新增互斥条件缩小原正常合同。
// 必须按实际命令提供足够内存：压缩命令可跨过 header.length，也可写出超过
// width * height 的数据；本函数没有源长度检查或失败回滚。
// destinationCapacity为目标区字节容量，oversize在入口清零；输出需求超限时置位并返回nullptr。
// PNG复制、RD声明尺寸/调色板及压缩命令实际输出均在写入前检查，失败可能保留已写入的前缀。
//
// widthOut、heightOut 保留原 32 位位模式；paletteLengthOut 先于解码写入。
// 解码成功后依次写 lengthOut、widthOut、heightOut。压缩 lengthOut 为
// width * height，无压缩为 width * height + *paletteLengthOut，保留原 W32 数值宽度。
// 容量计算使用U64，原正常输出仍保留W32；不补零或钳制，不宣原x86调用ABI二进制兼容。
std::uint8_t* ReadGraphicData(
    std::uint8_t const* source,
    std::uint8_t* const* destination,
    std::uint32_t* widthOut,
    std::uint32_t* heightOut,
    std::uint32_t* lengthOut,
    std::uint32_t* paletteLengthOut,
    std::size_t destinationCapacity,
    bool& oversize, const GraphicInfo* record = nullptr) noexcept;

} // namespace cg::resource
