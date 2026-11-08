"""Independent acceptance tests for the LUMA3D L3APACK container.

The exact-byte fixture below was authored from the wire-format specification,
not by calling pack.py.  The mutation helpers rebuild the outer header SHA256
so structural rejection is proven independently of top-level integrity.
"""

import hashlib
import struct
import unittest

from pathlib import Path
import sys
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"tools"))
import asset_pack as pack

HEADER = struct.Struct("<8sIIIIQ32s")
RECORD = struct.Struct("<64sQQIIII32s")
HEADER_FIELDS = (
    "magic", "version", "count", "record_size", "flags", "total_size",
    "digest",
)
RECORD_FIELDS = (
    "name", "offset", "size", "dtype_id", "element_count", "alignment",
    "reserved", "digest",
)

# One entry: name "a", u8, payload 00.  Total = 64 + 128 + 1 + 31 pad = 224.
EXACT_FIXTURE = bytes.fromhex(
    "4c33415041434b0001000000010000008000000000000000e000000000000000"
    "b8ab8a844cff6874a9173666d81afe9a378fbd46e9b77d7d60ee59f9d7bb5e4b"
    "6100000000000000000000000000000000000000000000000000000000000000"
    "0000000000000000000000000000000000000000000000000000000000000000"
    "c000000000000000010000000000000001000000010000002000000000000000"
    "6e340b9cffb37a989ca544e6bb780a2c78901d3fb33738768511a30617afa01d"
    "0000000000000000000000000000000000000000000000000000000000000000"
)


def _entry(name, dtype, data):
    return {"name": name, "dtype": dtype, "alignment": 32, "data": data}


def _rehash_outer(blob, **changes):
    """Recompute header total_size and container SHA256 after a mutation."""
    fields = list(HEADER.unpack_from(blob, 0))
    fields[5] = len(blob)
    fields[6] = hashlib.sha256(blob[64:]).digest()
    for key, value in changes.items():
        fields[HEADER_FIELDS.index(key)] = value
    return HEADER.pack(*fields) + blob[64:]


def _rewrite_record(blob, index, field, value):
    """Change one record field and deliberately restore outer integrity."""
    fields = list(RECORD.unpack_from(blob, 64 + index * 128))
    fields[RECORD_FIELDS.index(field)] = value
    changed = bytearray(blob)
    RECORD.pack_into(changed, 64 + index * 128, *fields)
    return _rehash_outer(bytes(changed))


def _record(blob, index):
    return RECORD.unpack_from(blob, 64 + index * 128)


def _two_entries():
    return [
        _entry("first", "u16", b"\x01\x02\x03\x04"),
        _entry("second", "u32", bytes(range(8))),
    ]


class ExactFixtureTests(unittest.TestCase):
    def test_hardcoded_fixture_matches_pack_byte_for_byte(self):
        blob = pack.pack([_entry("a", "u8", b"\x00")])
        self.assertEqual(blob, EXACT_FIXTURE)
        self.assertEqual(len(blob), 224)

    def test_hardcoded_fixture_header_and_record_fields(self):
        magic, version, count, record_size, flags, total_size, digest = (
            HEADER.unpack_from(EXACT_FIXTURE, 0)
        )
        self.assertEqual(magic, b"L3APACK\0")
        self.assertEqual((version, count, record_size, flags), (1, 1, 128, 0))
        self.assertEqual(total_size, len(EXACT_FIXTURE))
        self.assertEqual(
            digest, hashlib.sha256(EXACT_FIXTURE[64:]).digest()
        )
        name, offset, size, dtype_id, element_count, alignment, reserved, rhash = (
            _record(EXACT_FIXTURE, 0)
        )
        self.assertEqual(name, b"a\0" + b"\0" * 62)
        self.assertEqual((offset, size, dtype_id), (192, 1, 1))
        self.assertEqual((element_count, alignment, reserved), (1, 32, 0))
        self.assertEqual(rhash, hashlib.sha256(b"\x00").digest())

    def test_hardcoded_fixture_unpack(self):
        self.assertEqual(
            pack.unpack(EXACT_FIXTURE),
            [{
                "name": "a",
                "dtype": "u8",
                "alignment": 32,
                "data": b"\x00",
                "offset": 192,
                "size": 1,
                "count": 1,
                "sha256": hashlib.sha256(b"\x00").hexdigest(),
            }],
        )


class RoundTripTests(unittest.TestCase):
    def test_mixed_types_payloads_order_and_32_byte_offsets(self):
        entries = [
            _entry("alpha", "u8", b"\x00\xff\x10"),
            _entry("_beta2", "u16", bytes(range(6))),
            _entry("Gamma_3", "u32", bytes(range(12))),
            _entry("float4", "f32", struct.pack("<f", 1.5)),
        ]
        blob = pack.pack(entries)
        decoded = pack.unpack(blob)
        self.assertEqual([item["name"] for item in decoded],
                         [item["name"] for item in entries])
        self.assertEqual([item["data"] for item in decoded],
                         [item["data"] for item in entries])
        self.assertEqual([item["dtype"] for item in decoded],
                         [item["dtype"] for item in entries])
        self.assertEqual([item["offset"] for item in decoded],
                         [576, 608, 640, 672])
        self.assertEqual([item["size"] for item in decoded], [3, 6, 12, 4])
        self.assertEqual([item["count"] for item in decoded], [3, 3, 3, 1])
        self.assertEqual(len(blob), 704)
        for item, source in zip(decoded, entries):
            self.assertEqual(item["alignment"], 32)
            self.assertEqual(item["offset"] % 32, 0)
            self.assertEqual(item["sha256"],
                             hashlib.sha256(source["data"]).hexdigest())

    def test_pack_is_deterministic_and_preserves_caller_order(self):
        entries = _two_entries()
        first = pack.pack(entries)
        second = pack.pack(entries)
        self.assertEqual(first, second)
        self.assertEqual([x["name"] for x in pack.unpack(first)],
                         ["first", "second"])
        reversed_blob = pack.pack(list(reversed(entries)))
        self.assertEqual([x["name"] for x in pack.unpack(reversed_blob)],
                         ["second", "first"])


class BoundaryTests(unittest.TestCase):
    def test_maximum_name_length_is_accepted(self):
        name = "x" * 63
        blob = pack.pack([_entry(name, "u8", b"\x00")])
        decoded = pack.unpack(blob)
        self.assertEqual(decoded[0]["name"], name)
        self.assertEqual(len(blob), 224)

    def test_maximum_entry_count_is_accepted(self):
        many = [_entry("r%d" % i, "u8", b"\x00") for i in range(4096)]
        blob = pack.pack(many)
        decoded = pack.unpack(blob)
        self.assertEqual(len(decoded), 4096)
        self.assertEqual(decoded[0]["name"], "r0")
        self.assertEqual(decoded[-1]["name"], "r4095")
        self.assertEqual(len(blob), 655424)
        self.assertEqual(len(blob) % 32, 0)
        self.assertTrue(all(item["offset"] % 32 == 0 for item in decoded))


class PackRejectionTests(unittest.TestCase):
    def assert_bad_entry(self, entry):
        with self.assertRaises(ValueError):
            pack.pack([entry])

    def test_hostile_names(self):
        for name in ("", "a/b", "a\\b", "a\0b", "é", "1abc", "a-b", "a b",
                     "x" * 64, ".dot", 123, None):
            with self.subTest(name=name):
                self.assert_bad_entry(_entry(name, "u8", b"\x00"))

    def test_duplicate_names(self):
        with self.assertRaises(ValueError):
            pack.pack([_entry("same", "u8", b"\x00"),
                       _entry("same", "u16", b"\x00\x00")])

    def test_wrong_dtype(self):
        for dtype in ("u64", "U8", "", 1, None):
            with self.subTest(dtype=dtype):
                self.assert_bad_entry(_entry("x", dtype, b"\x00"))

    def test_zero_and_misaligned_payload_lengths(self):
        for dtype, data in (("u8", b""), ("u16", b"\x01"),
                            ("u32", b"\x01\x02\x03"),
                            ("f32", b"\x00" * 3)):
            with self.subTest(dtype=dtype, data=data):
                self.assert_bad_entry(_entry("x", dtype, data))

    def test_alignment_must_be_exact_integer_32(self):
        for alignment in (0, 16, 31, 33, 64, True, "32", 32.0):
            with self.subTest(alignment=alignment):
                entry = _entry("x", "u8", b"\x00")
                entry["alignment"] = alignment
                self.assert_bad_entry(entry)

    def test_data_must_be_bytes(self):
        for data in (bytearray(b"\x00"), memoryview(b"\x00"), "x", [0],
                     None):
            with self.subTest(data=data):
                self.assert_bad_entry(_entry("x", "u8", data))

    def test_missing_extra_and_non_dict_entries(self):
        for key in ("name", "dtype", "alignment", "data"):
            entry = _entry("x", "u8", b"\x00")
            del entry[key]
            with self.subTest(key=key):
                self.assert_bad_entry(entry)
        entry = _entry("x", "u8", b"\x00")
        entry["extra"] = 1
        self.assert_bad_entry(entry)
        for entry in ("x", None, b"x"):
            with self.subTest(entry=entry):
                self.assert_bad_entry(entry)

    def test_entry_count_limits(self):
        with self.assertRaises(ValueError):
            pack.pack([])
        with self.assertRaises(ValueError):
            pack.pack(tuple([_entry("x", "u8", b"\x00")]))
        too_many = [_entry("r%d" % i, "u8", b"\x00") for i in range(4097)]
        with self.assertRaises(ValueError):
            pack.pack(too_many)


class HeaderAndOverflowTests(unittest.TestCase):
    def test_header_field_rejections_with_recomputed_outer_sha(self):
        blob = pack.pack([_entry("a", "u8", b"\x00")])
        for key, value in (("version", 2), ("record_size", 64),
                           ("flags", 1), ("count", 0), ("count", 4097)):
            with self.subTest(key=key, value=value):
                with self.assertRaises(ValueError):
                    pack.unpack(_rehash_outer(blob, **{key: value}))

    def test_magic_and_total_size_mismatch(self):
        blob = pack.pack([_entry("a", "u8", b"\x00")])
        with self.assertRaises(ValueError):
            pack.unpack(_rehash_outer(blob, magic=b"BADMAGIC"))
        fields = list(HEADER.unpack_from(blob, 0))
        fields[5] = len(blob) + 32
        with self.assertRaises(ValueError):
            pack.unpack(HEADER.pack(*fields) + blob[64:])

    def test_overflow_bounds_in_records(self):
        blob = pack.pack([_entry("a", "u8", b"\x00")])
        max_u64 = (1 << 64) - 1
        for field, value in (("offset", max_u64), ("size", max_u64),
                             ("element_count", 0xFFFFFFFF)):
            with self.subTest(field=field):
                with self.assertRaises(ValueError):
                    pack.unpack(_rewrite_record(blob, 0, field, value))

    def test_unpack_rejects_non_bytes_and_short_input(self):
        for blob in (bytearray(EXACT_FIXTURE), memoryview(EXACT_FIXTURE),
                     "x", None):
            with self.subTest(blob=type(blob).__name__):
                with self.assertRaises(ValueError):
                    pack.unpack(blob)
        for cut in (0, 1, 63):
            with self.subTest(cut=cut):
                with self.assertRaises(ValueError):
                    pack.unpack(EXACT_FIXTURE[:cut])


class DirectoryInvariantTests(unittest.TestCase):
    def setUp(self):
        self.blob = pack.pack(_two_entries())

    def _reject(self, blob):
        with self.assertRaises(ValueError):
            pack.unpack(blob)

    def test_record_fields_with_outer_sha_recomputed(self):
        first_name = _record(self.blob, 0)[0]
        mutations = [
            ("name", b"\0" * 64),
            ("name", b"bad\0" + b"X" * 60),
            ("name", b"bad name\0" + b"\0" * 55),
            ("name", first_name),
            ("offset", 319),
            ("offset", 352 + 32),
            ("offset", 353),
            ("size", 0),
            ("size", 7),
            ("dtype_id", 5),
            ("element_count", 0),
            ("element_count", 99),
            ("alignment", 16),
            ("reserved", 1),
            ("digest", b"\0" * 32),
        ]
        for field, value in mutations:
            # Duplicate-name mutation targets the second record; all other
            # mutations target the first record.
            target = 1 if (field == "name" and value == first_name) else 0
            with self.subTest(field=field, value=value, target=target):
                self._reject(_rewrite_record(self.blob, target, field, value))

    def test_overlap_between_payloads_is_rejected(self):
        self._reject(_rewrite_record(self.blob, 1, "offset", 320))

    def test_header_digest_of_directory_actually_recomputed(self):
        # Sanity: the mutation helper really restores valid outer integrity.
        mutated = _rewrite_record(self.blob, 0, "reserved", 1)
        self.assertEqual(
            HEADER.unpack_from(mutated, 0)[6],
            hashlib.sha256(mutated[64:]).digest(),
        )

    def test_payload_mutation_with_stale_record_hash(self):
        changed = bytearray(self.blob)
        first_offset = _record(self.blob, 0)[1]
        changed[first_offset] ^= 0xFF
        self._reject(_rehash_outer(bytes(changed)))

    def test_payload_mutation_with_outer_sha_but_stale_top_level(self):
        changed = bytearray(self.blob)
        changed[_record(self.blob, 0)[1]] ^= 0xFF
        with self.assertRaises(ValueError):
            pack.unpack(bytes(changed))

    def test_zero_padding_mutation_with_corrected_outer_sha(self):
        first_end = _record(self.blob, 0)[1] + _record(self.blob, 0)[2]
        self.assertLess(first_end, _record(self.blob, 1)[1])
        changed = bytearray(self.blob)
        changed[first_end] = 1
        self._reject(_rehash_outer(bytes(changed)))

    def test_final_padding_mutation_with_corrected_outer_sha(self):
        blob = pack.pack([_entry("solo", "u8", b"\x01\x02\x03")])
        last_end = _record(blob, 0)[1] + _record(blob, 0)[2]
        self.assertLess(last_end, len(blob))
        changed = bytearray(blob)
        changed[last_end] = 1
        self._reject(_rehash_outer(bytes(changed)))


class TruncationAndExtraDataTests(unittest.TestCase):
    def test_truncations_are_rejected(self):
        blob = pack.pack(_two_entries())
        cuts = {0, 1, 63, 64, 191, 192, 223, 319, 320, 351, 383,
                len(blob) - 1}
        for cut in sorted(cuts):
            with self.subTest(cut=cut):
                with self.assertRaises(ValueError):
                    pack.unpack(blob[:cut])

    def test_extra_bytes_are_rejected(self):
        blob = pack.pack([_entry("solo", "u8", b"\x01\x02\x03")])
        with self.assertRaises(ValueError):
            pack.unpack(blob + b"\0")
        with self.assertRaises(ValueError):
            pack.unpack(blob + b"\0" * 32)
        # Even with a corrected header total and outer SHA, trailing aligned
        # zero bytes are not part of the minimal final padding.
        with self.assertRaises(ValueError):
            pack.unpack(_rehash_outer(blob + b"\0" * 32))


if __name__ == "__main__":
    unittest.main()
