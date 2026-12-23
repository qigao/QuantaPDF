"""Regenerate the built-in horizontal CJK CMaps from pinned Adobe data.

Run with a directory of original CMaps or use --download with a fresh
directory. Only the generated numeric tables are needed by the build.
"""
import argparse
import hashlib
from pathlib import Path
import re
import subprocess


OUTPUT = Path(__file__).resolve().parents[2] / "src/backend/adobe_cjk_data.inc"
BASE = "https://raw.githubusercontent.com/adobe-type-tools/"
ENCODINGS = BASE + "cmap-resources/f5cf3bca7fdfeaceb77aa82847e974f2306c20b4"
UNICODE = BASE + "mapping-resources-pdf/2dd5e53fb74a01718b9dfd448a0d1cce6fff2aa5/pdf2unicode"
CID_TABLE = ENCODINGS + "/Adobe-GB1-6/cid2code.txt"
CID_DIGEST = "ed89f0b27bec2d7772ba9f2b757f0d0a6b9af34966bd9f230caf271d5dcbf2f0"
GB1 = {
    "GB-EUC-H": "9c2b268c5fbcc9a23aa76d2f199c97fa9fbfcc0ef43f9f320bb367a6b0a47b20",
    "GBpc-EUC-H": "ec6132762b28650eb0c8483ea9387af39acb9d8aca432cb1e4f79a1058e1cd40",
    "GBK-EUC-H": "6c88b308f122966de14696d819800bc89be2538fa14fa41f474e36b20cea11c6",
    "GBKp-EUC-H": "d6ef0e6c393bd065f5b646b7dc87fe8df88f3608a9264fb5727b552418352d5a",
    "GBK2K-H": "7d945768331212eadca4a9c35390405efa72cf1be7f064cef170aa68cdab0be9",
    "UniGB-UCS2-H": "d2b100a68c016190347c6e0ecee3e7d6d1accd7395d7e803bf88b7ffef156725",
    "UniGB-UTF16-H": "3750279409a96fb3a8ce1fbc25eb95bab4ff7ade023e4e0df6bd33258a3a8726",
    "Adobe-GB1-UCS2": "368b40ec05568faf323cfbbddf23c60d566bbc88e366981eb6541b026381a3b8",
}
SOURCES = {
    "Adobe-GB1-6": GB1,
    "Adobe-CNS1-7": {
        "B5pc-H": "7a2af623d66158fd9b2eae590d3b0373b2e73125f008befda26c40a6c5d396fb",
        "HKscs-B5-H": "46b4d44a0d38cf188a88f42688f10a03aed8d67be80c141a1404abacc01ee191",
        "ETen-B5-H": "b6e5e42d94f6642842f6a42445c1df29d3874c6d1a91a38a05c9d7e4b57f0ce6",
        "ETenms-B5-H": "051a38392481d6069608f41962ef9393e142797a8977d7f7fbd534b051a6e231",
        "CNS-EUC-H": "61a5163ddf2dcbeed5efc4c8e9a612c7b3c5a0c062df75b2b3d73e3e46e7a299",
        "UniCNS-UCS2-H": "fe9c7f1557d58875bc4a16edf377ee0d8c579eaee778135adefbbed1f868c017",
        "UniCNS-UTF16-H": "074d175c8c6827184d064f2c48cbe0ba4957bd525fd864184717518acf4db970",
        "Adobe-CNS1-UCS2": "8375afd535e153a7e3bcf448be93e5012b26229547a20d52520e46e3c386351f",
    },
    "Adobe-Japan1-7": {
        "83pv-RKSJ-H": "77f7a0f11fe2ee160baa6446b47b8a66cda41aac4ab777fb92c192198a521377",
        "90ms-RKSJ-H": "e0b104bcc8dfb3c2d3e025e12c59182d7e0ee1b5df6f55bc8550d4b3fc83ecd3",
        "90msp-RKSJ-H": "10b15c3b208d35f9b2764b0dd00e52de59170aa3f102387e7c388dfaa2290fc0",
        "90pv-RKSJ-H": "bda3f87262c61ef5a34097737f7306fb160d769f357b72ad251d11384a3848d2",
        "Add-RKSJ-H": "630d4689f3d17000208452c855d9360dc1f769f102b7d29c17ea11973b28aaa7",
        "EUC-H": "5cceeaf017e9f813079bbc17d8e750072e50042a01e521c9f9c18efabd596cba",
        "Ext-RKSJ-H": "00cd02206daf64e633d1c13b979fb20652a554d87fd9f2f0ca94065156ea8b71",
        "H": "f90323c3fd16e107b02c888167739f210af7144beba1bda83949069535db3346",
        "UniJIS-UCS2-H": "05d064e6b373edf83890e26d7d2a2339482fad265eaf0a2b92ab528af33b5a54",
        "UniJIS-UCS2-HW-H": "782f9d14dffa2a538302c8aa02b7d4650ff41d3bbe49215546c66a786be92bed",
        "UniJIS-UTF16-H": "5cf77ed38c25262dba845676738a887afe45e44425c3dd2489334c4d8c510fcb",
        "Adobe-Japan1-UCS2": "6a9693361647a37996312cc57071bb79f8c06411207be7c730a83fda1254cd82",
    },
    "Adobe-Korea1-2": {
        "KSC-EUC-H": "90e9250027a7a84fc7a2542f91fe61e3a71299214aaa75c617e12a55dfaa0943",
        "KSCms-UHC-H": "f3e3719b2db01f1c27e5f8b85cfec0d6f018239fb999cd03bbe10084a9f4645a",
        "KSCms-UHC-HW-H": "129c4892d7d21a5f188af469d06673994c9395bd61c33987a0652261d27a7f7b",
        "KSCpc-EUC-H": "6d2ec35d3aad68c4cba6d93849d8b7b9b8c34572c50b7361ccb6bf338c36f330",
        "UniKS-UCS2-H": "bb28e3e84154f49c311128a5700cc0187ce4957b10f18dee88089002db7e5501",
        "UniKS-UTF16-H": "0a1dc38d8dd4e1f55b5a3ab978a2b091109f88f4d08587bbb7864370cda8cfd5",
        "Adobe-Korea1-UCS2": "45bcf869acdcec2507f75836919e589e7137b9f9dbaa8e4975747035024248ef",
    },
}


def resource(directory, download, url, digest):
    path = directory / url.rsplit("/", 1)[1]
    if download:
        subprocess.run(["curl", "-fsSL", url, "-o", str(path)], check=True)
    raw = path.read_bytes()
    if hashlib.sha256(raw).hexdigest() != digest:
        raise ValueError(f"unexpected SHA-256 for {path}")
    return raw.decode("ascii")


def sections(text):
    """Parse the counted sections of these specific, hash-checked files."""
    lines = iter(text.splitlines())
    for line in lines:
        match = re.fullmatch(r"(\d+) begin(\w+)", line)
        if not match:
            continue
        count, op = match.groups()
        for _ in range(int(count)):
            yield op, next(lines).split()
        if next(lines) != "end" + op:
            raise ValueError(f"bad {op} section")


def read_map(text, reverse, parent=None):
    spaces, mapping, notdef = (list(parent[0]), {}, parent[2]) if parent else ([], {}, None)
    for op, args in sections(text):
        if op == "codespacerange":
            spaces.append(tuple(bytes.fromhex(s[1:-1]) for s in args))
        elif op == "notdefrange":
            if notdef is not None or [int(s[1:-1], 16) for s in args[:2]] != [0, 31]:
                raise ValueError("unexpected notdef range")
            notdef = int(args[2])
        else:
            kind = "bf" if reverse else "cid"
            if op not in (kind + "char", kind + "range"):
                raise ValueError(op)
            first, last = (int(s[1:-1], 16) for s in (args[0], args[-2]))
            value = int(args[-1][1:-1], 16) if reverse else int(args[-1])
            for code in range(first, last + 1):
                raw = code.to_bytes(len(args[0][1:-1]) // 2, "big")
                if code in mapping or not any(
                    len(raw) == len(lo) and all(a <= b <= c for a, b, c in zip(lo, raw, hi))
                    for lo, hi in spaces
                ):
                    raise ValueError(f"invalid or duplicate code {code:x}")
                dest = value + code - first
                if not reverse and not 0 < dest <= 65535:
                    raise ValueError(f"bad CID {dest}")
                mapping[code] = dest
    return spaces, parent[1] | mapping if parent else mapping, notdef


def supplement_six(table, reverse, gbk, utf16):
    # Adobe-GB1-UCS2 v9 covers supplements 0..5. For supplement 6 only,
    # Adobe's CID table gives a unique UTF-32 value for every added CID.
    # Require both encoding CMaps to agree, leaving v9 entries untouched.
    if len(reverse) != 30284:
        raise ValueError("unexpected Adobe-GB1-UCS2 coverage")
    for row in table.splitlines():
        if not row or not row[0].isdigit():
            continue
        fields = row.split("\t")
        cid = int(fields[0])
        if cid < 30284:
            continue
        scalar = int(fields[13], 16)
        units = int.from_bytes(chr(scalar).encode("utf-16-be"), "big")
        if (cid != len(reverse) or utf16[units] != cid or
                gbk[int(fields[9], 16)] != cid):
            raise ValueError(f"inconsistent Adobe-GB1-6 CID {cid}")
        reverse[cid] = units
    if len(reverse) != 30572:
        raise ValueError("incomplete Adobe-GB1-6 coverage")


def numbers(values):
    return "".join("    " + ",".join(map(str, values[i:i+16])) + ",\n"
                   for i in range(0, len(values), 16))


def view(data):
    return '{"' + "".join(f"\\x{n:02x}" for n in data) + '",' + str(len(data)) + '}'


def unicode_table(out, ordering, mapping):
    # One scalar per entry unless the CID expands to a sequence. Use offsets
    # above Unicode's range for length-prefixed sequences (including IVSes).
    scalars, sequences = [], []
    for cid in range(max(mapping) + 1):
        value = mapping.get(cid, 0xfffd)
        raw = value.to_bytes(2 * max(1, (value.bit_length() + 15) // 16), "big")
        codes = list(map(ord, raw.decode("utf-16-be")))
        if 0 in codes:
            raise ValueError(f"unexpected NUL in {ordering} CID {cid}")
        if len(codes) == 1:
            scalars.append(codes[0])
        else:
            scalars.append(0x110000 + len(sequences))
            sequences.extend([len(codes), *codes])
    for suffix, values in (("scalars", scalars), ("sequences", sequences)):
        out.append(f"inline constexpr uint32_t {ordering}_{suffix}[] = {{\n" + numbers(values) + "};\n")
    out.append(f'inline constexpr collection {ordering}{{"{ordering}", "/Adobe-{ordering}-UCS2", '
               f'{ordering}_scalars, {ordering}_sequences}};\n')


def generate(directory, download):
    out = ["// Derived from Adobe CMaps by tools/qualification/native_cjk_cmaps.py.\n",
           "// See THIRD_PARTY.md for provenance, modifications and redistribution terms.\n"]
    blocks, encodings = {}, []
    collections = []
    for folder, sources in SOURCES.items():
        ordering = folder.split("-")[1]
        reverse = f"Adobe-{ordering}-UCS2"
        maps = {}
        for name, digest in sources.items():
            base = UNICODE if name == reverse else f"{ENCODINGS}/{folder}/CMap"
            text = resource(directory, download, f"{base}/{name}", digest)
            parent = re.search(r"^/(\S+) usecmap$", text, re.M)
            maps[name] = read_map(text, name == reverse, maps[parent[1]] if parent else None)
        mapping = maps.pop(reverse)[1]
        if ordering == "GB1":
            supplement_six(resource(directory, download, CID_TABLE, CID_DIGEST),
                           mapping, maps["GBK2K-H"][1], maps["UniGB-UTF16-H"][1])
        unicode_table(out, ordering, mapping)
        collections.append("&" + ordering)
        encode_tables(out, ordering, maps, blocks, encodings)
    out.append("inline constexpr const collection *collections[] = {" + ",".join(collections) + "};\n")
    out.append("inline constexpr uint16_t blocks[][64] = {\n")
    for block in blocks:
        out.append("  {\n" + numbers(block) + "  },\n")
    out.append("};\ninline constexpr encoding encodings[] = {\n")
    return "".join(out + encodings + ["};\n"])


def encode_tables(out, ordering, maps, blocks, encodings):
    for name, (spaces, mapping, notdef) in maps.items():
        key = "map_" + name.replace("-", "_")
        out.append(f"inline constexpr space {key}_spaces[] = {{\n")
        for low, high in spaces:
            out.append("    {" + view(low) + "," + view(high) + "},\n")
        out.append("};\n")
        # Share identical blocks across encodings. In these CMaps no
        # single-byte code aliases a two-byte code of the same value.
        index = []
        for base in range(0, 65536, 64):
            block = tuple(mapping.get(k, 0) for k in range(base, base + 64))
            index.append(blocks.setdefault(block, len(blocks)))
        out.append(f"inline constexpr uint16_t {key}_index[] = {{\n" + numbers(index) + "};\n")
        runs = []
        for code in sorted(k for k in mapping if k > 65535):
            if runs and runs[-1][1] + 1 == code and mapping[code - 1] + 1 == mapping[code]:
                runs[-1][1] = code
            else:
                runs.append([code, code, mapping[code]])
        wide = "{}"
        if runs:
            wide = key + "_wide"
            out.append(f"inline constexpr cid_range {wide}[] = {{\n")
            for first, last, cid in runs:
                out.append(f"    {{0x{first:x}u,0x{last:x}u,{cid}}},\n")
            out.append("};\n")
        encodings.append(f'    {{"/{name}",&{ordering},{key}_spaces,{key}_index,{wide},{notdef or 0}}},\n')


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--download", action="store_true")
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    if args.download:
        args.directory.mkdir(parents=True)
    result = generate(args.directory, args.download)
    if args.check:
        if OUTPUT.read_text(encoding="ascii") != result:
            raise SystemExit(f"{OUTPUT} differs from the pinned maps")
    else:
        OUTPUT.write_bytes(result.encode("ascii"))
