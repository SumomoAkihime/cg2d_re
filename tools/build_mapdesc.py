"""从战棋服生成 C++ 客户端大地图标注。输入只读，不覆盖现有文件。"""
from argparse import ArgumentParser
from collections import Counter, defaultdict
from pathlib import Path
import json
import struct


def clean(s):
    return " ".join(s.split()).split("|")[0].strip()


def generate(data):
    stats = Counter()
    maps = {}
    for f in sorted((data / "map").iterdir()):
        if not f.is_file() or not f.name.partition("_")[0].isdecimal():
            continue
        with f.open("rb") as stream:
            h = stream.read(60)
        if len(h) < 44 or not h.startswith(b"LS2MAP"):
            continue
        floor, width, height = struct.unpack_from(">H", h, 6)[0], *struct.unpack_from(">HH", h, 40)
        if floor == 65535:
            if len(h) < 58 or not 14 <= struct.unpack_from(">I", h, 44)[0] <= f.stat().st_size - 44:
                continue
            floor = struct.unpack_from(">i", h, 48)[0]
        if int(f.name.partition("_")[0]) != floor or not width or not height:
            continue
        try:
            name = clean(h[8:39].split(b"\0")[0].decode("gbk"))
        except UnicodeDecodeError:
            name = ""
        maps[floor] = (width, height, name)

    def valid(m, x, y):
        return m in maps and 0 <= x < maps[m][0] and 0 <= y < maps[m][1]

    warps, people = defaultdict(set), defaultdict(set)
    for line in (data / "warp.txt").read_text(encoding="utf-8-sig").splitlines():
        if not line.strip() or line.lstrip().startswith("#"):
            continue
        _, m, x, y, dest, dx, dy = map(int, line.split("\t"))
        stats["warp_rows"] += 1
        if not valid(m, x, y) or not valid(dest, dx, dy):
            stats["warp_without_verified_map_or_bounds"] += 1
            continue
        warps[m, x, y].add((dest, dx, dy))

    for line in (data / "npc.txt").read_bytes().splitlines():
        if not line.strip() or line.lstrip().startswith(b"#"):
            continue
        stats["npc_rows"] += 1
        a = line.split(b"\t")
        try:
            if len(a) < 24 or int(a[7]) != 0 or int(a[20]) <= 0 or not a[1].strip() or a[0].lower() in (
                    b"warp", b"seplay", b"watchex", b"watchevent", b"watch", b"mic"):
                stats["not_named_actor"] += 1
                continue
            m, x, y, *rest = map(int, a[8:17])
            if rest != [x,y] * 3:
                stats["not_stationary"] += 1
                continue
            if not valid(m, x, y):
                stats["npc_without_verified_map_or_bounds"] += 1
                continue
            name = clean(a[1].decode("gbk"))
        except (ValueError, UnicodeDecodeError):
            stats["invalid_npc"] += 1
            continue
        if name and name not in ("无", "无名", "NULL", "NONE", "-"):
            people[m, x, y].add(name)
        else:
            stats["empty_name"] += 1

    lines = []
    for m, x, y in sorted(set(warps) | set(people)):
        k = m, x, y
        if k in warps:
            kind = 0
            names = sorted({maps[d][2] or f"地图{d}" for d, _, _ in warps[k]})
            stats["multi_destination"] += int(len(warps[k]) > 1)
            stats["same_cell_as_npc"] += int(k in people)
            stats["entrances"] += 1
            name = "入口·" + "／".join(names[:2]) + ("等" if len(names) > 2 else "")
        else:
            kind = 6
            names = sorted(people[k])
            stats["npc_points"] += 1
            name = "／".join(names[:2]) + ("等" if len(names) > 2 else "")
        lines.append(f"{m}\t{kind}\t{x}\t{y}\t{name}\t0\t0\r\n")
    assert stats["entrances"] and stats["npc_points"]
    stats["floors"] = len({k[0] for k in set(warps) | set(people)})
    return "".join(lines).encode("gbk"), stats


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("data", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    result, counts = generate(args.data)
    with args.output.open("xb") as out:
        out.write(result)
    print(json.dumps(counts, ensure_ascii=False, sort_keys=True))
