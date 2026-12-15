#pragma once

#include <yaml-cpp/yaml.h>

#include <cstdint>
#include <string>

namespace cg::automation::json {

inline constexpr char StringTag[] = "tag:yaml.org,2002:str";
inline constexpr char IntegerTag[] = "tag:yaml.org,2002:int";
inline constexpr char BooleanTag[] = "tag:yaml.org,2002:bool";
inline constexpr char FloatTag[] = "tag:yaml.org,2002:float";

// YAML::Node 的普通标量赋值只保留文本，显式类型用于 JSON 网络边界。
inline YAML::Node TaggedScalar(const std::string& value, const char* tag)
{
    YAML::Node node(value);
    node.SetTag(tag);
    return node;
}

inline YAML::Node String(std::string value) { return TaggedScalar(value, StringTag); }
inline YAML::Node Integer(std::int64_t value) { return TaggedScalar(std::to_string(value), IntegerTag); }
inline YAML::Node Unsigned(std::uint64_t value) { return TaggedScalar(std::to_string(value), IntegerTag); }
inline YAML::Node Boolean(bool value) { return TaggedScalar(value ? "true" : "false", BooleanTag); }
inline YAML::Node Null() { return YAML::Node(YAML::NodeType::Null); }
inline YAML::Node Object() { return YAML::Node(YAML::NodeType::Map); }
inline YAML::Node Array() { return YAML::Node(YAML::NodeType::Sequence); }

} // namespace cg::automation::json
