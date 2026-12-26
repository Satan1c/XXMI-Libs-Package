# Texture Filtering

Filter usage allows to replace textures in pixel-shader resource slots (`ps-t`) based on visual similarity. Instead of relying on a fixed slot index or resource hash, a **Filter** identifies a texture by its dHash, a compact visual fingerprint.

This is useful when the same texture can appear in different `ps-t` slots, or when its CRC32 hash changes between mip levels or game resource quality tiers.

For the **[Filter]** section syntax and available properties, see the [Filter overview](README.md).

## Options

| Option | Default | Description |
| ------ | ------- | ----------- |
| `match_dhash` | - | Reference dHash of the texture to find. |
| `match_format` | - | Excludes candidates whose SRV format differs. |
| `match_confidence` | `0.75` | Minimum dHash similarity, from `0.0` to `1.0`. See [Texture Similarity and Confidence](#texture-similarity-and-confidence). |

`match_dhash` and `match_format` are described in [Filter Declaration](filter-declaration.md).

## Filter-Based Texture Slot Overriding

Assign a replacement Resource to a filtered pixel-shader texture slots:

```ini
[CommandListExample]
ps-t[FilterTexture] = ref ResourceTexture
DrawIndexed = 1000, 0, 0

[FilterTexture]
match_format = BC7_UNORM
match_dhash = 8cb4796369a42c84

[ResourceTexture]
filename = Texture.dds
```

This searches for textures matching `FilterTexture` in the eligible `ps-t` slots declared by the pixel shader that was bound when the [snapshot](#capturing-the-initial-texture-snapshot) was captured, then binds `ResourceTexture` to the slot or slots with the best qualifying match. If `match_format` is specified, candidates with a different format are excluded before the dHash comparison.

Without an option, `ref` is used for texture slots, custom resources, `iniparams` and cursor resources, and `copy` for any other source. `ps-t[FilterTexture] = null` unbinds the matched slots. A source that holds no resource changes nothing, with or without `unless_null`.

> DHashes are included in texture names of extracted objects by **EFMI Tools** and **WWMI Tools** as `d=` and are sourced from `log.txt` of frame dumps made with **XXMI DLL v1.3.2+**.

> Filter-based slot matching currently supports pixel-shader resource slots (`ps-t`) only.
>
> `ps-t[FilterFoo]` can only be assigned to. To read the matching slot, use `src-ps-t[FilterFoo]`. See [Game Bindings](../resources/game-bindings.md#matching).

For the underlying dHash comparison, Hamming-distance calculation, and confidence-to-distance conversion, see [Texture Filtering - Advanced](texture-filtering-advanced.md).

### Texture Similarity and Confidence

Use `match_confidence` to control how closely a candidate texture must resemble the Filter's reference texture:

```ini
[FilterTexture]
match_format = BC7_UNORM
match_dhash = 8cb4796369a42c84
match_confidence = 0.90
```

When omitted, `match_confidence` defaults to `0.75` (75%). Higher values require a closer visual match; lower values allow more variation.

- Increase the confidence when visually similar texture states are being confused with one another.
- Lower the confidence only when the intended texture is not being matched.

For example, wet and dry versions of a material may look similar. A stricter threshold can help prevent one state from being mistaken for the other. If a stricter value stops the intended texture from matching, check the reference dHash and format before lowering the threshold.

### Conditional Texture Switching

Use ordinary INI flow control to choose between replacement Resources while keeping the same Filter:

```ini
if $toggle_a == 1
    ps-t[FilterTexture] = ref ResourceTexture_A
else
    ps-t[FilterTexture] = ref ResourceTexture_B
endif
```

Both branches use `FilterTexture` to identify the target texture. The condition determines which replacement Resource is bound.

### Replacing Multiple Textures

A modded draw often needs several textures replaced, such as diffuse, normal, and light maps.

Assign a separate Filter to each replacement:

```ini
[CommandListDrawBody]
ps-t[FilterDiffuse] = ref ResourceDiffuse
ps-t[FilterNormalMap] = ref ResourceNormalMap
DrawIndexed = 1000, 0, 0

[ResourceDiffuse]
filename = Diffuse.dds

[FilterDiffuse]
match_format = BC7_UNORM
match_dhash = 8cb4796369a42c84

[ResourceNormalMap]
filename = NormalMap.dds

[FilterNormalMap]
match_format = BC5_UNORM
match_dhash = 56577a2d6a2759a8
```

Each Filter is matched against the [initial texture snapshot](#capturing-the-initial-texture-snapshot), rather than against a texture installed by an earlier Filter-based assignment. This gives all assignments a consistent baseline, even when multiple Filters target the same slot.

When multiple Filter assignments target the same slot, a later assignment can replace the current match if it finds an **equally good or better match**. This prevents a weaker match from overwriting a stronger one without unnecessarily rejecting equally similar replacements.

### Reusing a Filter for Consecutive Replacements

The same Filter can be reused across consecutive replacement assignments. This is useful when separate custom draw calls (for example, INI-toggleable parts) need different replacement textures while targeting the same original texture.

For example:

```ini
; Draw the first 1000 indices using ResourceDiffuseA.
ps-t[FilterDiffuse] = ref ResourceDiffuseA
DrawIndexed = 1000, 0, 0

; Draw the next 1000 indices using ResourceDiffuseB and the same Filter.
ps-t[FilterDiffuse] = ref ResourceDiffuseB
DrawIndexed = 1000, 1000, 0
```

Each assignment matches against the original texture stored in the [initial texture snapshot](#capturing-the-initial-texture-snapshot), rather than against a texture installed by a previous assignment.

The snapshot lasts for one draw or dispatch call of the game, so this holds for every INI draw that runs during that call. The first Filter-based assignment in the next draw call of the game captures the current `ps-t` bindings again. If a replacement is still bound then, Filters match against the replacement and not the original texture. [Restore the snapshot](#restoring-the-initial-texture-snapshot) before the draw call ends to avoid this.

To prevent weaker matches from overriding better ones, the implementation tracks the best match accepted for each slot during the current draw. A replacement is applied only when both conditions are met:

1. Its similarity ties the Filter's best match across all eligible slots for the current assignment.
2. Its similarity is equal to or greater than the best similarity previously accepted for that slot.

A subsequent assignment can therefore replace an earlier one with an equally good match, while a less similar match is still rejected.

A Filter without `match_dhash` gives every slot that passes its options a perfect match. All of those slots get the replacement, and during the same draw call a later Filter with `match_dhash` can replace them only when its dHash is identical.

### Capturing the Initial Texture Snapshot

The **initial texture snapshot** is the set of `ps-t` bindings saved at a particular point in time. "Initial" is relative to that capture point; it does not necessarily mean the textures originally bound by the game.

If no snapshot has been captured explicitly, the toolkit captures one automatically immediately before processing the first Filter-based assignment (`ps-t[FilterTexture] =`). Any texture changes made before that first assignment are therefore included in the automatic snapshot.

Use `Run = SnapshotInitialTextures` to choose exactly when the snapshot is captured:

```ini
; Save the current texture bindings before changing any slots.
Run = SnapshotInitialTextures

; Override a slot directly.
ps-t0 = ref ResourceFallback

; Filter matching still uses the snapshot captured above.
ps-t[FilterDiffuse] = ref ResourceDiffuse
ps-t[FilterNormalMap] = ref ResourceNormalMap
DrawIndexed = 1000, 0, 0
```

A snapshot can be captured only once for a given draw call of the game. Further `SnapshotInitialTextures` calls during that draw call are ignored.

Some model importers and mod INI templates manage snapshot capture automatically. Check their command lists before adding an explicit snapshot:

- **EFMI** captures a snapshot immediately before calling `[CommandList\EFMIv1\Callback_Component_DrawCustom]` for each instance of an instanced draw.
- **WWMI Tools**' latest `mod.ini` template captures a snapshot in `[CommandListTriggerResourceOverrides]`.

### Restoring the Initial Texture Snapshot

Use `Run = RestoreInitialTextures` to restore the `ps-t` bindings saved in the snapshot. A restore works only in the draw call of the game that captured the snapshot, including its `post` commands. A restore in a later draw call clears the snapshot without restoring anything. A slot that the pixel shader declares and that was empty at the snapshot is emptied again. Other slots keep their texture.

```ini
Run = SnapshotInitialTextures

; Try a Filter assignment, then undo it before the draw.
ps-t[FilterDiffuse] = ref ResourceDiffuseA

Run = RestoreInitialTextures

; Assign the textures that the draw uses.
ps-t[FilterDiffuse] = ref ResourceDiffuse
ps-t[FilterNormalMap] = ref ResourceNormalMap
DrawIndexed = 1000, 0, 0
```

A captured snapshot can be restored several times within the same draw call. Restoring it also resets the per-slot best-match tracking, allowing subsequent Filter assignments to be evaluated against the restored bindings.

Some model importers and mod INI templates perform restoration automatically. Check their cleanup flow before adding an explicit restore:

- **EFMI** restores the snapshot after calling `[CommandList\EFMIv1\Callback_Component_DrawCustom]` for each instance of an instanced draw.
- **WWMI Tools**' latest `mod.ini` template restores the snapshot in `[CommandListCleanupSharedResources]`.

## Realistic Example

This example replaces the diffuse and normal map of an outfit in one draw. The dHash values are placeholders; use the values from your own `log.txt`.

```ini
[CommandListOutfit]
Run = SnapshotInitialTextures
ps-t[FilterOutfitDiffuse] = ref ResourceOutfitDiffuse
ps-t[FilterOutfitNormal] = ref ResourceOutfitNormal
DrawIndexed = 1500, 0, 0

[FilterOutfitDiffuse]
match_format = BC7_UNORM
match_dhash = 8cb4796369a42c84
match_confidence = 0.90

[FilterOutfitNormal]
match_format = BC5_UNORM
match_dhash = 56577a2d6a2759a8

[ResourceOutfitDiffuse]
filename = Outfit_Diffuse.dds

[ResourceOutfitNormal]
filename = Outfit_Normal.dds
```

- `[CommandListOutfit]` runs when the draw is triggered. Its first line saves the bindings. The first Filter assignment would save them too, so this line is optional.
- Each `ps-t[...]` line binds a replacement to the slot whose texture matches its Filter.
- `match_format` removes candidates in another format before the dHash comparison.
- `match_confidence = 0.90` allows up to 6 differing bits. The normal map uses the default of 0.75, which allows up to 16.
- `DrawIndexed = 1500, 0, 0` draws 1500 indices from the first index of the buffer.
- The `[Filter...]` and `[Resource...]` sections can appear before or after the command list.
