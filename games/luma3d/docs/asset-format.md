# L3APACK version 1

This is a build-time format, common to the two board profiles. All integers and
float payloads use little-endian order. Packed assets require a little-endian C
target; generated headers reject a different target at compile time. No native
pointers or ABI-dependent structure padding is serialized.

## Container

| Field | Offset | Type / meaning |
|---|---:|---|
| magic | 0 | 8 bytes `L3APACK\0` |
| version | 8 | u32, exactly 1 |
| count | 12 | u32, 1..4096 |
| record size | 16 | u32, exactly 128 |
| flags | 20 | u32, zero |
| total bytes | 24 | u64, exact file length |
| body SHA-256 | 32 | 32 bytes, digest of all bytes from offset 64 |

The directory starts at byte 64. Each 128-byte record is:

| Field | Record offset | Type / meaning |
|---|---:|---|
| name | 0 | C identifier, 1..63 ASCII bytes, NUL and zero-filled remainder |
| offset | 64 | u64, absolute byte offset in container |
| length | 72 | u64, nonzero payload bytes |
| element type | 80 | u32: 1=u8, 2=u16, 3=u32, 4=f32 |
| element count | 84 | u32, exactly length / element width |
| alignment | 88 | u32, exactly 32 bytes |
| reserved | 92 | u32, zero |
| payload SHA-256 | 96 | 32 bytes |

Records and payloads retain input order. Each payload starts at the next
32-byte boundary; alignment bytes are zero. The last resource is followed only
by minimal zero alignment padding. Duplicate names, overlapping payloads,
nonminimal gaps, reserved values, inconsistent counts, truncation and extra
bytes are errors even if the enclosing SHA is recomputed. SHA-256 detects
corruption, not malicious replacement with an entirely rehashed container.

## Native bindings

`packed_assets.S` includes the pack once in `.rodata.l3assets`. Each named C
symbol aliases its resource's byte offset and records its byte size. The anchor
and all resource addresses are 32-byte aligned. This requires the GNU-compatible
assembler used by both tested toolchains; it is not a generic C-only solution.

Primitive numeric arrays use their corresponding wire type. Pointer-free
compound records use the `u8` container type; `assets/resource_index.json` separately
records their actual C type, shape, explicit wire fields and element byte size.
Examples are `L3Vec3={f32,f32,f32}`, `L3AssetPart={u16,u16,f32,f32,f32}` and
`SurfaceBounds={f32,f32,f32,f32,u32}`. Their bytes are independently checked against
original C objects, and native size assertions compile on both targets.

Array declarations retain dimensions, so existing `sizeof(array)` use remains
valid. Catalogues containing pointers or strings remain native C; no pointer
fix-up or runtime conversion is introduced. Materials, mesh groups, scene,
height/collision data and all existing GPU formats preserve their semantics.

The pack is validated during preparation. Changing an asset intentionally means
regenerating and revalidating the pack/index, not editing a byte in place. The
Makefile tracks the binary as an input. Runtime integrity checks are outside
this experiment: it has no runtime loader or untrusted SD parser.
