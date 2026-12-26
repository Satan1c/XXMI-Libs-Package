# Texture Filtering - Advanced

This page explains how Filter matching compares texture fingerprints and how `match_confidence` controls the allowed difference. It is an advanced companion to the [Texture Filtering](texture-filtering.md) usage guide.

## Options

| Option | Default | Description |
| ------ | ------- | ----------- |
| `match_dhash` | - | Reference 64-bit dHash, as up to 16 hex digits, or a list joined by `\|`. |
| `match_confidence` | `0.75` | Minimum similarity, from `0.0` to `1.0`. Converted to a maximum distance in [section 4](#4-how-match_confidence-becomes-a-distance-limit-and-how-to-tune-it). |

## Minimal Example

```ini
[FilterTexture]
match_dhash = 8cb4796369a42c84
match_confidence = 0.90
```

This Filter accepts a candidate that differs from the reference in at most 6 bits.

## 1. What Is dHash?

A **difference hash (dHash)** is a compact fingerprint of an image or texture. Rather than comparing every pixel, it records a pattern of local changes in sampled image values. The result is a 64-bit value that can be compared quickly with another dHash.

The Filter system uses dHash to find texture resources that are visually similar even when their underlying bytes or resource hashes differ. It is a similarity signal, not a unique identifier: different textures can produce the same or similar dHashes.

The DLL reads 9x8 samples from the texture and averages the four channels of each one. A bit is 1 when a sample is brighter than its right neighbour. When all 64 bits are 0, as for a single-colour texture, the hash is made from the RGBA value of the centre sample instead, so flat textures of different colours can be told apart.

The DLL chooses the mip level used to create the fingerprint. By default, it uses the smallest mip whose shorter side is at least 256 pixels, with mip 0 as the fallback. The size is set by `dhash_mip_size` in [`[Rendering]`](../../../common/settings/rendering.md). `0` uses the largest mip with uploaded data.

Only a 2D texture with one array slice, no MSAA and the shader resource bind flag has a dHash, and only when the game uploaded or copied data into it. Texture arrays, cube maps, 3D textures and render targets that are only drawn to have none, so a filter with `match_dhash` never matches them. The first calculation also needs the immediate context: on a deferred context a texture that was not hashed before has no dHash.

### Computation and Performance

The dHash is computed on the GPU by a dedicated compute shader. The resulting 64-bit hash is then transferred back to the CPU through a synchronous readback and cached until the game writes to the texture through `Map`, `UpdateSubresource`, `GenerateMips`, `ResolveSubresource` or a copy. After that the texture has no dHash, unless `dhash_allow_rehash = 1` is set. The new dHash then uses only the mips written by the latest update, so there is none when that update skipped mip 0 and wrote only mips below the size limit. Because the hash is cached, the readback is normally a one-time cost per resource rather than work repeated for every draw that uses it.

A typical end-to-end dHash operation takes around 0.5 ms, with most of that time spent transferring the result from the GPU to the CPU rather than running the shader itself. In common modding scenarios, this overhead is generally not noticeable. It could become more significant if hundreds of distinct modded textures need to be hashed in the same frame, since each new resource may require its own readback.

Asynchronous readback could reduce the synchronization cost, but the current implementation uses synchronous readback.

## 2. What Is Hamming Distance?

The **Hamming distance** between two bit strings is the number of bit positions at which they differ. Since a dHash contains 64 bits, the Hamming distance between two dHashes is an integer from 0 to 64:

- `0`: all 64 bits are identical.
- `1`: one bit differs.
- `6`: six bits differ.
- `64`: every bit differs.

When only one of the two hashes is 0, the distance is 64.

The distance is calculated by XOR-ing the two hashes and counting the number of set bits in the result. This count is also called the *population count* or *popcount*.

For example:

```text
reference:  8cb4796369a42c84
candidate:  8cb4796369a42cbb
            ----------------
XOR:        000000000000003f
```

`0x3f` contains six set bits, so the Hamming distance is **6**.

The calculation is:

$$
D(H_r,H_c)=\mathrm{popcount}(H_r\oplus H_c)
$$

where:

- $H_r$ is the Filter's reference dHash;
- $H_c$ is the candidate texture's dHash;
- $\oplus$ is bitwise XOR;
- `popcount` counts the set bits in the XOR result.

A smaller distance means the fingerprints have more bits in common.

## 3. Hamming Distance as a Similarity Score

Because a dHash contains 64 bits, its Hamming distance can be converted into a normalized bit-similarity score:

$$
S=1-\frac{D}{64}
$$

Here, $D$ is the Hamming distance and $S$ is the fraction of matching bits. Expressed as a percentage, multiply $S$ by 100.

| Hamming distance | Matching bits | Normalized similarity |
|---:|---:|---:|
| 0 | 64 / 64 | 100% |
| 1 | 63 / 64 | 98.4375% |
| 3 | 61 / 64 | 95.3125% |
| 6 | 58 / 64 | 90.625% |
| 8 | 56 / 64 | 87.5% |
| 16 | 48 / 64 | 75% |
| 32 | 32 / 64 | 50% |
| 64 | 0 / 64 | 0% |

Each bit accounts for $1/64$, or **1.5625 percentage points**, of the score. Consequently, the score is discrete: it has only 65 possible values, from 0% to 100% in steps of 1.5625 percentage points.

This percentage describes **how many hash bits agree**. It is not a measurement of pixel equality, perceived visual similarity, or the probability that two textures represent the same material. Two textures can look similar but have a noticeable Hamming distance, and different textures can coincidentally have similar hashes.

## 4. How `match_confidence` Becomes a Distance Limit and How to Tune It

`match_confidence` sets the minimum normalized dHash similarity required for a candidate to qualify. The DLL converts it into an integer maximum Hamming distance:

$$
D_{\max}=\lfloor(1-C)\times64\rfloor
$$

where:

- $C$ is `match_confidence`, expressed as a value from 0 to 1;
- `64` is the number of bits in the dHash;
- $\lfloor\cdot\rfloor$ discards the fractional part;
- $D_{\max}$ is the maximum number of differing bits allowed.

A candidate qualifies when its Hamming distance is less than or equal to that limit:

$$
D(H_r,H_c)\leq D_{\max}
$$

The comparison is inclusive: a candidate at the limit is accepted, while a candidate one bit beyond it is rejected.

### Example: `match_confidence = 0.90`

```ini
[FilterTexture]
match_dhash = 8cb4796369a42c84
match_confidence = 0.90
```

The configured confidence becomes:

$$
D_{\max}=\lfloor(1-0.90)\times64\rfloor
        =\lfloor6.4\rfloor
        =6
$$

The candidate may therefore differ from the reference by at most six bits:

- Distance **6**: accepted.
- Distance **7**: rejected.

A distance of 6 means 58 of 64 bits match, which is a normalized similarity of 90.625%. A distance of 7 means 57 of 64 bits match, or approximately 89.0625%, so it falls below the configured threshold.

### Confidence Is Quantized

The conversion produces an integer distance limit, not a fractional one. This means that small changes to `match_confidence` may have no effect until the formula crosses a whole-bit boundary. The effective threshold can therefore be slightly stricter than the configured percentage suggests.

| Configured confidence | Distance before truncation | Maximum differing bits | Lowest accepted bit similarity |
|---:|---:|---:|---:|
| `0.75` | 16.00 | 16 | 75.0000% |
| `0.80` | 12.80 | 12 | 81.2500% |
| `0.85` | 9.60 | 9 | 85.9375% |
| `0.90` | 6.40 | 6 | 90.6250% |
| `0.95` | 3.20 | 3 | 95.3125% |
| `0.98` | 1.28 | 1 | 98.4375% |
| `0.99` | 0.64 | 0 | 100.0000% |

A few practical consequences:

- The default `0.75` allows up to 16 differing bits.
- `0.90` allows up to 6 differing bits, not 6.4.
- A confidence greater than `0.984375` produces a zero-bit limit. The candidate dHash must then match the reference exactly.
- `1.0` also requires an exact 64-bit dHash match.

### Practical Tuning

Start with the default confidence of `0.75`. Adjust it according to the kind of mismatch you observe:

- **Unwanted similar textures are being selected:** increase confidence to make the maximum distance smaller. For example, move from `0.75` (16 bits) to `0.90` (6 bits), or to `0.95` (3 bits).
- **The intended texture is not being selected:** first verify the reference dHash and the texture/mip variant used to generate it. If those are correct, lower confidence to allow a larger distance.
- **Wet/dry or material-state variants are confused:** try a stricter threshold, because these textures may share a broadly similar pattern but differ in enough sampled comparisons to distinguish them.
- **You need a predictable adjustment:** think in terms of the resulting bit budget rather than changing the decimal value by tiny increments. Each one-bit reduction raises the required bit similarity by 1.5625 percentage points.

Before relaxing the threshold, check that `match_dhash` was copied from the intended texture and that it represents the mip variant the DLL will use for hashing. `ps-t0->HammingDistance(FilterTexture)` returns the actual distance; see [Resource Metadata](../resources/resource-metadata.md#hammingdistancefilterreferencetexture). Add `match_format` when the format is known and should be required. Lowering confidence increases tolerance but also increases the risk of false positives; raising it reduces false positives but may reject legitimate variants.

### How the Best-Match Selection Works

`match_confidence` determines the maximum Hamming distance allowed for a candidate to qualify. When multiple texture slots qualify, the Filter selects only the slot or slots with the **lowest Hamming distance** across all eligible slots.

All slots tied at this global best distance are considered for replacement, subject to an additional per-slot check that prevents weaker matches from overwriting better ones.

The implementation tracks the best Hamming distance previously accepted for each slot during the current draw. A subsequent Filter assignment can replace that slot only when its new match has an equal or lower Hamming distance:

- **Equal distance:** accepted. This allows different replacement Resources with identical similarity to be applied consecutively.
- **Lower distance:** accepted. This represents an improvement in similarity, allowing stronger matches to win.
- **Higher distance:** rejected. A weaker match cannot overwrite a better one.

Importantly, each assignment is evaluated against the [initial texture snapshot](texture-filtering.md#capturing-the-initial-texture-snapshot), not against textures installed by previous assignments.

This allows the same Filter to be reused across consecutive assignments with different replacement Resources, without requiring `RestoreInitialTextures` between them.

Restoring the initial snapshot also resets per-slot best-match tracking, allowing subsequent assignments to start a new matching sequence.

### What `match_confidence` Does Not Mean

`match_confidence` is a deterministic comparison threshold. It is not:

- a statistical probability that the candidate is the correct texture;
- a machine-learning confidence score;
- a percentage of pixels that are identical;
- a direct measurement of color difference;
- a guarantee that two textures depict the same object or material.

It controls the maximum Hamming distance between two 64-bit dHashes. The distance is the measurement; `match_confidence` determines how much difference is allowed.

## Realistic Example

Wet and dry versions of a ground texture can share a format and a similar pattern. A strict threshold keeps each Filter from matching the other state.

```ini
[FilterGroundWet]
match_format = BC7_UNORM
match_dhash = 8cb4796369a42c84
match_confidence = 0.95

[FilterGroundDry]
match_format = BC7_UNORM
match_dhash = 1363895a02495a04
match_confidence = 0.95

[ResourceGroundWet]
filename = GroundWet.dds

[ResourceGroundDry]
filename = GroundDry.dds

[CommandListGround]
ps-t[FilterGroundWet] = ref ResourceGroundWet
ps-t[FilterGroundDry] = ref ResourceGroundDry
DrawIndexed = 600, 0, 0
```

- `match_format` removes candidates in another format before the comparison.
- `match_confidence = 0.95` gives a limit of 3 differing bits, because `(1 - 0.95) * 64 = 3.2` is truncated to 3.
- Each `ps-t[...]` line binds the replacement Resource to the slot whose texture matches its Filter.
- `DrawIndexed = 600, 0, 0` draws 600 indices from the first index of the buffer.
