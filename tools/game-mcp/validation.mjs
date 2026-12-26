export const uint64Max = '18446744073709551615';
export const uint64Pattern = '^(?:0|[1-9][0-9]{0,19})$';

export const isObject = (value) => value !== null && typeof value === 'object' && !Array.isArray(value);

export function validateValue(schema, value, path) {
  if (schema.enum && !schema.enum.includes(value)) return `${path} 的取值不在允许列表中。`;

  if (schema.type === 'object') {
    if (!isObject(value)) return `${path} 必须是对象。`;
    for (const key of schema.required ?? []) {
      if (!Object.hasOwn(value, key)) return `${path}.${key} 是必填参数。`;
    }
    for (const key of Object.keys(value)) {
      if (!Object.hasOwn(schema.properties, key)) return `${path} 含未声明的参数。`;
      const error = validateValue(schema.properties[key], value[key], `${path}.${key}`);
      if (error) return error;
    }
  } else if (schema.type === 'integer') {
    if (!Number.isSafeInteger(value) || value < schema.minimum || value > schema.maximum) {
      return `${path} 必须是允许范围内的整数。`;
    }
  } else if (schema.type === 'string') {
    if (typeof value !== 'string') return `${path} 必须是字符串。`;
    const length = [...value].length;
    if (length < schema.minLength || length > schema.maxLength) return `${path} 的长度超出范围。`;
    if (schema.pattern && !new RegExp(schema.pattern, 'u').test(value)) return `${path} 的格式无效。`;
    if (schema.pattern === uint64Pattern && value.length === uint64Max.length && value > uint64Max) {
      return `${path} 超出无符号 64 位整数范围。`;
    }
  } else if (schema.type === 'array') {
    if (!Array.isArray(value) || value.length < schema.minItems || value.length > schema.maxItems) {
      return `${path} 的项目数无效。`;
    }
    if (schema.uniqueItems && new Set(value).size !== value.length) return `${path} 包含重复项目。`;
    for (const item of value) {
      const error = validateValue(schema.items, item, path);
      if (error) return error;
    }
  } else if (schema.type === 'boolean' && typeof value !== 'boolean') {
    return `${path} 必须是布尔值。`;
  }
  return undefined;
}
