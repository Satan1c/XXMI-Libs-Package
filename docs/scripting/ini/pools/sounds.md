# Sounds

A pool element can hold a [sound](../sounds/README.md), so a command list can pick the sound to play by an index. The element only links to the `[Sound]` section. The volume, the speed and the voice belong to the section, so two elements with the same sound control the same playback.

```ini
[SoundRain]
filename = rain.wav

[SoundWind]
filename = wind.mp3

[PoolWeather]
pool_size = 2

[Constants]
global $i = 0
PoolWeather[0] = SoundRain
PoolWeather[1] = SoundWind

[CommandListPlayWeather]
Play = PoolWeather[$i]
```

## Storing a Sound

| Line | Effect |
| ---- | ------ |
| `PoolFoo[$i] = SoundBar` | The element links to the sound. |
| `PoolFoo[$i] = ref SoundBar` | Same. The other [copy options](../commands/copy.md#options) are not accepted with a sound. |
| `PoolFoo[*] = SoundBar` | Every element links to the sound. `PoolFoo = SoundBar` without `[*]` is not accepted. |
| `PoolFoo[$a] = PoolBar[$b]` | The element gets the sound of the other element. Every copy option links it. [Ranges](resources.md#pool-to-pool-ranges) do the same for each element. |
| `PoolFoo[$i] = null`, `PoolFoo[*] = null` | Clears the sound and the resource. |

These are command list lines. The `[Pool]` section itself has no option that lists sounds, so fill the pool in `[Constants]`, as above, or in a command list that it runs.

Clearing an element or giving it another sound does not stop a sound that plays. Use `Stop` first.

A sound follows the same rules as a resource for [expiration](declaration.md#element-expiration) and for the [element type](declaration.md#element-types): it replaces a resource or variable in the element, and is replaced by them, unless `pool_element_type_switch_reset = 0` is set.

## Using a Sound

A pool element can stand wherever a sound command or property takes a sound name:

```ini
Play = PoolFoo[$i]
Play = PoolFoo[$i + 1], 500
Stop = PoolFoo[$i]
PoolFoo[$i]->Volume = 0.5
PoolFoo[$i]->Speed += 0.1
$position = PoolFoo[$i]->Position
$status = PoolFoo[$i]->Status
```

* The index is evaluated each time the line runs. It follows the [index type](indexing.md) of the pool, so a `static` pool needs a number.
* A [filter pool](filter-pools.md) takes a filter or a match: `Play = PoolFoo[Filter.Name]` and `Play = PoolFoo->Match(ps-t0)`.
* `Length` and `Playing` work too. See [Properties](../sounds/README.md#properties) for all of them. `Position` can only be read.
* The `condition` of a `[Key]` or `[Preset]` section cannot read these properties through a pool. Test them with `if` in a command list.

When the element holds no sound, `Play`, `Stop` and assignments to its properties do nothing, and every property reads `0`.

### Ranges

`Stop` and assignments to `Volume` and `Speed` also take a [range](resources.md#pool-to-pool-ranges) or `[*]`:

```ini
Stop = PoolFoo[*]
Stop = PoolFoo[$a:$b]
PoolFoo[*]->Volume = 0.5
PoolFoo[0:3]->Speed = 1.5
```

* Elements without a sound are skipped. A sound that is in the range twice is set or stopped once.
* No file is loaded by these lines. `Stop` also cancels a `Play` that waits for its file.
* `Play` starts one sound and a read gives one value, so both refuse a range or `[*]`. The line logs a warning at config load and does nothing. Compound operators such as `+=` refuse it too.
* A [filter pool](filter-pools.md) has no index range, so it takes neither form.

## Loading

A sound that no line names in `Play`, `Stop` or a property is decoded by its first `Play`, not at config load. A pool with many sounds therefore uses RAM only for the ones that were played. See [Loading](../sounds/README.md#loading).
