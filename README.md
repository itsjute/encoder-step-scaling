# encoder-step-scaling

Speed-dependent step size for rotary encoders in LVGL UIs, like a mouse wheel: turned slowly, one detent moves the value by one grid point; turned fast or for a sustained spin, by up to ten. The value always stays on the grid the caller specifies.

![Step size per detent: tier from dt, floor from streak, gain is the maximum, gain gives grid points](docs/step-scaling.svg)

## Files

| File | Contents |
| --- | --- |
| `App/Inc/app_encoder_accel.h` | Interface |
| `App/Src/app_encoder_accel.c` | Implementation |
| `docs/step-scaling.svg` | Figure above |

## Requirements

- LVGL 9 (developed against 9.5.0), with `LV_USE_ARC` and `LV_USE_SLIDER` enabled.
- `lv_tick_get()` counts milliseconds.
- All functions run on the LVGL thread.
- One encoder per system: the measurement state is a single module-wide variable.

## Integration

1. Add both files to the project.
2. In the encoder's LVGL read callback, call `app_encoder_accel_observe()` **on every call**, before LVGL processes the detents. Pass the detent count on to LVGL unchanged.

   ```c
   static void encoder_read(lv_indev_t *indev, lv_indev_data_t *data)
   {
       data->enc_diff = hw_take_detents();
       data->state    = hw_button_state();

       lv_group_t *group = lv_indev_get_group(indev);
       const bool adjusting = (group != NULL) && lv_group_get_editing(group);
       app_encoder_accel_observe(data->enc_diff, adjusting);
   }
   ```

   `adjusting` is true when the detents change a value and false when they only move the focus. With `false` the state is reset, so spinning fast through navigation never skips an entry.

3. Change the value either through a widget or directly:

   - **`lv_slider` or `lv_arc` (including subclasses):** call `app_encoder_accel_attach(obj, base)` once, after setting the range. In the edit mode of an LVGL group, the widget must receive one `LV_EVENT_KEY` per detent, with `LV_KEY_RIGHT`/`LV_KEY_UP` or `LV_KEY_LEFT`/`LV_KEY_DOWN`. Touch and pointer input stay unchanged.

     ```c
     lv_slider_set_range(slider, 0, 100);
     app_encoder_accel_attach(slider, 1);
     ```

   - **Own value handling:** for each batch of detents, call `value = app_encoder_accel_apply(value, min, max, base, detents);` after `observe()` has run for the same batch.

`base` is the grid spacing in the value's units, for example `1` for a percentage or `10` for a setpoint specified in tens.

## Algorithm

### State

| Field | Initial | Meaning |
| --- | ---: | --- |
| `last_tick` | 0 | Time of the last detent in ms. `0` means: no previous detent. |
| `last_dir` | 0 | Direction of the last detent, `+1` or `-1`. |
| `streak` | 0 | Number of consecutive detents in the same direction, at most 255. |
| `gain` | 1 | Gain of the last detent: 1, 2, 4 or 8. |

### Constants

| Name | Value |
| --- | ---: |
| `ACCEL_IDLE_MS` | 180 ms |
| `ACCEL_DT_X2_MS` | 110 ms |
| `ACCEL_DT_X4_MS` | 65 ms |
| `ACCEL_DT_X8_MS` | 35 ms |
| `ACCEL_STREAK_X2` | 4 |
| `ACCEL_STREAK_X4` | 10 |
| `ACCEL_STREAK_X8` | 18 |

`tier(dt)`: `dt < 35` gives 8, `dt < 65` gives 4, `dt < 110` gives 2, otherwise 1.

`floor(streak)`: `streak ≥ 18` gives 8, `streak ≥ 10` gives 4, `streak ≥ 4` gives 2, otherwise 1.

`multiplier(gain)`: gain 1 gives 1, gain 2 gives 2, gain 4 gives 5, gain 8 gives 10 grid points per detent.

### `app_encoder_accel_observe(raw_diff, adjusting)`

1. `adjusting` is false: reset the state to its initial values, done.
2. `raw_diff` is 0: done, state unchanged.
3. `dir = sign(raw_diff)`, `now = lv_tick_get()`.
4. For each of the `|raw_diff|` detents, with index `i` from 0:
   - `dt` is 181 if `last_tick` is 0. Otherwise `dt` is the time elapsed since `last_tick` for `i = 0`, and 17 (`35 / 2`, integer) for `i ≥ 1`.
   - `streak` becomes 1 if `dir ≠ last_dir` or `last_tick = 0` or `dt > 180`. Otherwise `streak` increases by 1, up to 255.
   - `last_dir = dir`, `last_tick = now`.
   - `gain = max(tier(dt), floor(streak))`.

`dt = 180` does not reset; `dt = 181` does.

### Effective gain

If `last_tick` is 0 or more than 180 ms have passed since `last_tick`, the gain is 1. Otherwise the stored `gain` applies.

### `app_encoder_accel_apply(value, min, max, base, detents)`

1. `detents = 0` or `max ≤ min`: return `value` unchanged, without clamping.
2. `grid = base` if `base > 1`, otherwise `grid = 1`.
3. `steps = detents × multiplier(effective gain)`.
4. `offset = clamp(value, min, max) − min`.
5. `cell = floor(offset / grid)` if `steps > 0`, otherwise `cell = ceil(offset / grid)`.
6. `target = min + (cell + steps) × grid`, computed in 64 bits.
7. Result: `min` if `target ≤ min`, `max` if `target ≥ max`, otherwise `target`.

The grid points are `min + k × grid`. A value that is not on the grid lands on the next grid point in the direction of rotation with its first step. `min` and `max` are always reachable, even if they are not on the grid themselves.

### `app_encoder_accel_attach(obj, base)`

Registers an `LV_EVENT_KEY` callback with `base` as user data. `obj = NULL` is ignored. The callback:

1. Determines `dir`: `+1` for `LV_KEY_RIGHT` or `LV_KEY_UP`, `-1` for `LV_KEY_LEFT` or `LV_KEY_DOWN`. Other keys: done.
2. Reads `min`, `max` and `value` from the `lv_arc` or `lv_slider`. Other widgets: done.
3. The callback runs after the widget's class handler, which has already moved the value by `dir` and sent `LV_EVENT_VALUE_CHANGED`. The step is therefore computed from `value − dir`: `target = apply(value − dir, min, max, base, dir)`.
4. `target = value`: done.
5. Otherwise set `target` (slider without animation) and send `LV_EVENT_VALUE_CHANGED`.

An attached widget therefore receives two `LV_EVENT_VALUE_CHANGED` per detent: one from the widget with the value moved by 1, and one with the final value. The second is omitted when the final value equals the value after the class handler.

## Example

Setpoint 0 to 5000, `base = 10`, current value 2000. The previous detent in the same direction was 50 ms ago, and this is the fifth detent in a row.

- `tier(50) = 4`, `floor(5) = 2`, `gain = 4`, `multiplier(4) = 5`.
- `steps = 1 × 5 = 5`, `offset = 2000`, `cell = 200`.
- `target = 0 + (200 + 5) × 10 = 2050`.
