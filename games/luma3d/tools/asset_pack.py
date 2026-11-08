"""LUMA3D build-time binary resource container (L3APACK version 1).

The container is a pure offline, little-endian wire format.  It stores opaque
payload bytes; callers provide the already little-endian numeric encoding.
There are no native pointers, no runtime loader and no allocation driven by
untrusted counts.

Wire layout:
  header   64 bytes  <8sIIIIQ32s
  records 128 bytes  <64sQQIIII32s each, immediately after the header
  payloads          next 32-byte aligned offset; zero alignment padding

All validation is explicit: malformed input raises ValueError with context.
"""

from __future__ import annotations

import hashlib
import re
import struct

# --- Fixed wire-format constants -------------------------------------------

MAGIC = b"L3APACK\0"
VERSION = 1
HEADER_STRUCT = struct.Struct("<8sIIIIQ32s")
RECORD_STRUCT = struct.Struct("<64sQQIIII32s")
HEADER_SIZE = HEADER_STRUCT.size          # 64
RECORD_SIZE = RECORD_STRUCT.size          # 128
ALIGNMENT = 32
MAX_ENTRIES = 4096
MAX_U32 = (1 << 32) - 1
MAX_U64 = (1 << 64) - 1

DTYPE_TO_ID = {"u8": 1, "u16": 2, "u32": 3, "f32": 4}
ID_TO_DTYPE = {value: key for key, value in DTYPE_TO_ID.items()}
DTYPE_WIDTH = {"u8": 1, "u16": 2, "u32": 4, "f32": 4}

ENTRY_FIELDS = ("name", "dtype", "alignment", "data")

# C identifier: ASCII letter/underscore first, then letters/digits/underscore.
_NAME_RE = re.compile(rb"[A-Za-z_][A-Za-z0-9_]*\Z")


def _fail(message):
    """Raise the single error type promised by the public contract."""
    raise ValueError(message)


def _require_int(value, label):
    """Return value only when it is a genuine integer (booleans are not)."""
    if isinstance(value, bool) or not isinstance(value, int):
        _fail(f"{label} must be an integer")
    return value


def _validate_name(name, index):
    """Validate and ASCII-encode a caller-supplied resource name."""
    if not isinstance(name, str):
        _fail(f"entry {index}: name must be a str")
    try:
        raw = name.encode("ascii")
    except UnicodeEncodeError:
        _fail(f"entry {index}: name must be ASCII")
    if not 1 <= len(raw) <= 63:
        _fail(f"entry {index}: name length must be 1..63")
    if not _NAME_RE.fullmatch(raw):
        _fail(f"entry {index}: name is not a C identifier")
    return raw


def _validate_data(data, dtype, index):
    """Validate payload bytes and return (size, element_count)."""
    if not isinstance(data, bytes):
        _fail(f"entry {index}: data must be bytes")
    size = len(data)
    if size == 0:
        _fail(f"entry {index}: data must be nonempty")
    width = DTYPE_WIDTH[dtype]
    if size % width:
        _fail(f"entry {index}: data size is not a multiple of dtype width")
    count = size // width
    if count > MAX_U32:
        _fail(f"entry {index}: element count exceeds 32-bit field")
    return size, count


def _align_up(value):
    """Round a nonnegative offset up to the fixed wire alignment."""
    return (value + ALIGNMENT - 1) & ~(ALIGNMENT - 1)


def _encode_entry(entry, index, seen_names):
    """Normalise one pack() entry, rejecting every unsupported value."""
    if not isinstance(entry, dict):
        _fail(f"entry {index}: must be a dict")
    for key in ENTRY_FIELDS:
        if key not in entry:
            _fail(f"entry {index}: missing {key!r}")
    for key in entry:
        if key not in ENTRY_FIELDS:
            _fail(f"entry {index}: unexpected field {key!r}")
    name_raw = _validate_name(entry["name"], index)
    if name_raw in seen_names:
        _fail(f"entry {index}: duplicate name {entry['name']!r}")
    seen_names.add(name_raw)
    dtype = entry["dtype"]
    if not isinstance(dtype, str) or dtype not in DTYPE_TO_ID:
        _fail(f"entry {index}: dtype must be one of u8, u16, u32, f32")
    alignment = _require_int(entry["alignment"], f"entry {index}: alignment")
    if alignment != ALIGNMENT:
        _fail(f"entry {index}: alignment must be exactly {ALIGNMENT}")
    size, count = _validate_data(entry["data"], dtype, index)
    return {
        "name": entry["name"],
        "name_raw": name_raw,
        "dtype": dtype,
        "dtype_id": DTYPE_TO_ID[dtype],
        "alignment": alignment,
        "data": entry["data"],
        "size": size,
        "count": count,
    }


def pack(entries):
    """Serialise an ordered list of resource entries into an L3APACK blob."""
    if not isinstance(entries, list):
        _fail("entries must be a list")
    if not 1 <= len(entries) <= MAX_ENTRIES:
        _fail(f"entry count must be 1..{MAX_ENTRIES}")

    seen_names = set()
    normalised = []
    for index, entry in enumerate(entries):
        normalised.append(_encode_entry(entry, index, seen_names))

    # Assign offsets in caller order.  The directory is fixed-size and starts
    # at byte 64; the first payload therefore follows it directly.
    offset = HEADER_SIZE + len(normalised) * RECORD_SIZE
    for item in normalised:
        item["offset"] = offset
        offset = _align_up(offset + item["size"])
        if offset > MAX_U64:
            _fail("container size exceeds 64-bit field")
    total_size = offset
    if total_size > MAX_U64:
        _fail("container size exceeds 64-bit field")

    body = bytearray()
    for item in normalised:
        record = RECORD_STRUCT.pack(
            item["name_raw"].ljust(64, b"\0"),
            item["offset"],
            item["size"],
            item["dtype_id"],
            item["count"],
            item["alignment"],
            0,  # reserved
            hashlib.sha256(item["data"]).digest(),
        )
        body.extend(record)
    for item in normalised:
        body.extend(item["data"])
        padding = _align_up(item["offset"] + item["size"]) - (
            item["offset"] + item["size"]
        )
        body.extend(b"\0" * padding)

    if len(body) != total_size - HEADER_SIZE:
        # Internal invariant: never expected from caller input.
        _fail("packed body length disagrees with computed size")
    header = HEADER_STRUCT.pack(
        MAGIC,
        VERSION,
        len(normalised),
        RECORD_SIZE,
        0,  # flags
        total_size,
        hashlib.sha256(body).digest(),
    )
    return header + bytes(body)


def _parse_name(raw, index):
    """Decode a record name, rejecting missing terminators and garbage fill."""
    nul = raw.find(b"\0")
    if nul < 0:
        _fail(f"record {index}: name has no NUL terminator")
    if any(raw[nul + 1:]):
        _fail(f"record {index}: name has nonzero bytes after NUL")
    name_bytes = raw[:nul]
    if not 1 <= len(name_bytes) <= 63:
        _fail(f"record {index}: name length must be 1..63")
    if not _NAME_RE.fullmatch(name_bytes):
        _fail(f"record {index}: name is not a C identifier")
    return name_bytes.decode("ascii")


def _validate_header(blob, magic, version, count, record_size, flags,
                     total_size, digest):
    """Validate fixed header fields and all count/size limits up front."""
    if magic != MAGIC:
        _fail("bad magic")
    if version != VERSION:
        _fail("unsupported version")
    if record_size != RECORD_SIZE:
        _fail("record_size must be 128")
    if flags != 0:
        _fail("flags must be zero")
    if not 1 <= count <= MAX_ENTRIES:
        _fail(f"entry count must be 1..{MAX_ENTRIES}")
    if total_size != len(blob):
        _fail("header total_size does not match actual file size")
    if total_size % ALIGNMENT:
        _fail("total_size is not 32-byte aligned")

    directory_end = HEADER_SIZE + count * RECORD_SIZE
    if directory_end > total_size:
        _fail("directory does not fit in container")
    actual = hashlib.sha256(blob[HEADER_SIZE:]).digest()
    if actual != digest:
        _fail("container SHA256 mismatch")
    return directory_end


def _parse_record(raw_record, index, seen_names):
    """Parse and structurally validate one 128-byte directory record."""
    (raw_name, offset, size, dtype_id, element_count, alignment, reserved,
     payload_digest) = RECORD_STRUCT.unpack(raw_record)
    name = _parse_name(raw_name, index)
    if name in seen_names:
        _fail(f"record {index}: duplicate name {name!r}")
    seen_names.add(name)
    dtype = ID_TO_DTYPE.get(dtype_id)
    if dtype is None:
        _fail(f"record {index}: invalid dtype id {dtype_id}")
    if alignment != ALIGNMENT:
        _fail(f"record {index}: alignment must be exactly {ALIGNMENT}")
    if reserved != 0:
        _fail(f"record {index}: reserved field must be zero")
    if size == 0:
        _fail(f"record {index}: payload must be nonempty")
    width = DTYPE_WIDTH[dtype]
    if size % width:
        _fail(f"record {index}: payload size is not a multiple of dtype width")
    if element_count != size // width:
        _fail(f"record {index}: element_count is inconsistent with size")
    return {
        "name": name,
        "dtype": dtype,
        "alignment": alignment,
        "offset": offset,
        "size": size,
        "count": element_count,
        "payload_digest": payload_digest,
    }


def unpack(blob):
    """Validate an L3APACK blob and return its entries in directory order."""
    if not isinstance(blob, bytes):
        _fail("blob must be bytes")
    if len(blob) < HEADER_SIZE:
        _fail("blob is shorter than the header")

    (magic, version, count, record_size, flags, total_size,
     digest) = HEADER_STRUCT.unpack_from(blob, 0)
    directory_end = _validate_header(
        blob, magic, version, count, record_size, flags, total_size, digest
    )

    entries = []
    seen_names = set()
    previous_end = directory_end
    for index in range(count):
        start = HEADER_SIZE + index * RECORD_SIZE
        item = _parse_record(
            blob[start:start + RECORD_SIZE], index, seen_names
        )

        # Payloads must start exactly at the next aligned offset.  This rejects
        # overlaps, oversized gaps, unaligned starts and premature data.
        expected_offset = _align_up(previous_end)
        if item["offset"] != expected_offset:
            _fail(
                f"record {index}: payload offset {item['offset']} does not "
                f"equal expected {expected_offset}"
            )
        if item["offset"] > total_size:
            _fail(f"record {index}: payload offset beyond file")
        if item["size"] > total_size - item["offset"]:
            _fail(f"record {index}: payload extends beyond file")
        padding = blob[previous_end:item["offset"]]
        if any(padding):
            _fail(f"record {index}: alignment padding is not zero")

        payload = blob[item["offset"]:item["offset"] + item["size"]]
        if hashlib.sha256(payload).digest() != item["payload_digest"]:
            _fail(f"record {index}: payload SHA256 mismatch")
        item["data"] = payload
        item["sha256"] = hashlib.sha256(payload).hexdigest()
        previous_end = item["offset"] + item["size"]
        entries.append(item)

    # Only minimal zero alignment padding may follow the final payload.
    if _align_up(previous_end) != total_size:
        _fail("trailing bytes or missing final alignment padding")
    if any(blob[previous_end:total_size]):
        _fail("final alignment padding is not zero")

    return [
        {
            "name": item["name"],
            "dtype": item["dtype"],
            "alignment": item["alignment"],
            "data": item["data"],
            "offset": item["offset"],
            "size": item["size"],
            "count": item["count"],
            "sha256": item["sha256"],
        }
        for item in entries
    ]
