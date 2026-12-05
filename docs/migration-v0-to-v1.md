# Migrating a game from API v0 to v1 (task 2-60, 2026-12-02)

`BMF_API_VERSION` went from 0 to 1 with the Phase 2 API freeze (review: docs/api-review-v1.md).
A game built against v0 does not start on a v1 runtime (`api_version` mismatch) and may not
compile. Every change below is a rename or a rule: no behavior, value or layout changed, so a
migrated game's replays, `state_layout_hash` and golden images stay valid. All games in this
repository were migrated in the same change.

## 1. Renames (search and replace, whole words)

| v0 | v1 |
|---|---|
| `BMF_T_<TYPE>` (`BMF_T_I32`, `BMF_T_F32`, `BMF_T_V2`, `BMF_T_PHYS`, ...) | `BMF_FIELD_<TYPE>` (`BMF_FIELD_I32`, ...) |
| `BMF_T_STRIDE` | `BMF_FIELD_STRIDE` |
| `BMF_T_COUNT` | `BMF_FIELD_TYPE_COUNT` |
| `BMF_PHYS_STATIC`, `BMF_PHYS_KINEMATIC`, `BMF_PHYS_DYNAMIC` | `BMF_PHYS_BODY_STATIC`, `BMF_PHYS_BODY_KINEMATIC`, `BMF_PHYS_BODY_DYNAMIC` |
| `BMF_PAD_LSTICK`, `BMF_PAD_RSTICK` | `BMF_PAD_LEFT_STICK`, `BMF_PAD_RIGHT_STICK` |
| `bmf_phys_body_is_awake` | `bmf_phys_body_awake` |

Order matters only for `BMF_T_COUNT` (replace it before the general `BMF_T_` prefix). A sed form:
`sed -i -E 's/\bBMF_T_COUNT\b/BMF_FIELD_TYPE_COUNT/g; s/\bBMF_T_([A-Z0-9_]+)\b/BMF_FIELD_\1/g'`.

## 2. No longer API (engine side)

These stay declared in bmf.h for the engine but are no longer documented or covered by the
compatibility rules; no game in the repository used them.

| Removed | Use instead |
|---|---|
| `bmf_crc32`, `bmf_adler32` | `bmf_hash` (one-shot) or `bmf_hasher_*` (streaming) |
| `bmf_insertion_sort_u32`, `bmf_insertion_sort_u64` | `bmf_sort_u32`, `bmf_sort_u64` (stable; insertion sort below 33 keys) |
| `bmf_f32_to_text` | `bmf_fmt_buf(buf, capacity, "%f", x)` (the same shortest round-trip text) |

## 3. `*_desc` structs: designated initializers only

Public structs named `*_desc` may gain fields in later v1 releases (zero = the earlier behavior).
Initialize them with designated initializers or their `_default()` constructor, never positionally;
`build test` (host check `api`) fails a positional one with `positional_desc_initializer`.

```c
// v0 (breaks when a field is appended):
bmf_tex_gradient_desc glow = { BMF_TEX_GRADIENT_RADIAL, { 32, 32 }, { 32, 1 }, 0xFFFFFFFFu, 0xFFFFFF00u, 1.5f };
// v1:
bmf_tex_gradient_desc glow = { .kind = BMF_TEX_GRADIENT_RADIAL, .from = { 32, 32 }, .to = { 32, 1 },
                               .from_color = 0xFFFFFFFFu, .to_color = 0xFFFFFF00u, .falloff = 1.5f };
```

The other public structs (math values, `bmf_camera`, `bmf_field` and `bmf_action` rows, `bmf_input`,
results) keep a fixed layout; positional initializers of them stay fine.

## 4. Version

`.api_version = BMF_API_VERSION` needs no change (it now reads 1). The protocol's `hello` answer
reports `"bmf":1`.
