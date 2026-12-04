import argparse
import gzip
import json
import os
import re
import struct

HEADER = 127
CHUNK = 8 << 20


def read_at(f, offset, length):
    f.seek(offset)
    data = f.read(length)
    if len(data) != length:
        raise SystemExit(f"short read at {offset}")
    return data


def copy_range(src, dst, offset, length):
    src.seek(offset)
    left = length
    while left:
        block = src.read(min(CHUNK, left))
        if not block:
            raise SystemExit(f"short read at {offset}")
        dst.write(block)
        left -= len(block)


def decode(data, compression):
    if compression in (0, 1):
        return data
    if compression == 2:
        return gzip.decompress(data)
    raise SystemExit(f"metadata compression {compression} is not supported")


def encode(data, compression):
    if compression in (0, 1):
        return data
    return gzip.compress(data, mtime=0)


def retitle(path, name, description, refuse):
    with open(path, "rb") as f:
        header = bytearray(read_at(f, 0, HEADER))
        if header[:7] != b"PMTiles" or header[7] != 3:
            raise SystemExit(f"{path}: not a PMTiles v3 archive")
        root_off, root_len, meta_off, meta_len, leaf_off, leaf_len, data_off, data_len = struct.unpack_from("<8Q", header, 8)
        compression = header[97]
        meta = json.loads(decode(read_at(f, meta_off, meta_len), compression))
        meta["name"] = name
        if description is not None:
            meta["description"] = description
        text = json.dumps(meta, ensure_ascii=False, separators=(",", ":"))
        for word in refuse:
            left = re.findall(r".{0,40}" + re.escape(word) + r".{0,40}", text, re.IGNORECASE)
            if left:
                raise SystemExit(f"{path}: metadata still contains {word!r}: {left[:3]}")
        new_meta = encode(text.encode("utf-8"), compression)
        root = read_at(f, root_off, root_len)
        tmp = path + ".retitle"
        with open(tmp, "wb") as out:
            new_meta_off = HEADER + root_len
            new_leaf_off = new_meta_off + len(new_meta)
            new_data_off = new_leaf_off + leaf_len
            struct.pack_into("<8Q", header, 8, HEADER, root_len, new_meta_off, len(new_meta),
                             new_leaf_off, leaf_len, new_data_off, data_len)
            out.write(header)
            out.write(root)
            out.write(new_meta)
            copy_range(f, out, leaf_off, leaf_len)
            copy_range(f, out, data_off, data_len)
    os.replace(tmp, path)
    print(f"{path}: name set to {name!r}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description="Set a PMTiles v3 archive's metadata name without touching its tiles.")
    parser.add_argument("file")
    parser.add_argument("name")
    parser.add_argument("--description")
    parser.add_argument("--refuse", action="append", default=[],
                        help="fail if the new metadata still contains this text (repeatable)")
    args = parser.parse_args()
    retitle(args.file, args.name, args.description, args.refuse)
