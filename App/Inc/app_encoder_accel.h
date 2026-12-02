/**
 * @file    app_encoder_accel.h
 * @brief   Shaft-speed measurement for the encoder, and the edit step scaling
 *          that uses it.
 *
 * Two halves of one idea. The read callback feeds every batch of detents through
 * app_encoder_accel_observe(), which measures how fast the shaft is turning.
 * Widgets that the encoder can edit opt in with app_encoder_accel_attach(),
 * which multiplies that speed onto the resolution the value is specified in, so
 * a long range can be crossed in about a turn without losing the ability to trim
 * it one increment at a time.
 *
 * The step is a whole multiple of that resolution and never anything else. A
 * step derived from the value range instead — say a thousandth of it — lands on
 * arbitrary increments like 3 or 19, and a setpoint that reads 2019 m³/h when the
 * plant is specified in tens is worse than useless: there is then no way to dial
 * in a round number at all.
 *
 * What is scaled is the step, not the detent count. LVGL expands one encoder
 * diff of n into n separate LV_KEY_RIGHT events and editable widgets move by a
 * single unit per key, so amplifying the diff instead would buy the same range
 * at the price of n value-changed events, n label updates and n invalidations
 * per detent.
 *
 * All functions must be called from the LVGL thread.
 */

#ifndef APP_ENCODER_ACCEL_H
#define APP_ENCODER_ACCEL_H

#include <stdbool.h>
#include <stdint.h>

#include "lvgl/lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief  Measure the shaft speed from one batch of detents.
 *
 * Uses the time between consecutive same-direction detents, and a short streak
 * count, to grade the turn from slow to fast. Direction changes and pauses
 * longer than the idle window drop it back to slow.
 *
 * Does not change the detent count. Call it from the LVGL encoder read callback
 * with the hardware (or host) count, and pass that same count on to LVGL.
 *
 * @param  raw_diff   Detents since the previous read; sign is direction.
 * @param  adjusting  true when these detents will move a value, false when they
 *                    only move the focus. Measuring is pointless in the latter
 *                    case and the state is cleared instead, so spinning hard
 *                    through the navigation rail can never skip an entry.
 */
void app_encoder_accel_observe(int16_t raw_diff, bool adjusting);

/**
 * @brief  Where @p value lands after @p detents, on a grid of @p base.
 *
 * One detent moves one grid point turned slowly and ten flat out, via the tiers
 * 1, 2, 5 and 10. The grid points are @p min + k * @p base. Because every step is
 * a whole number of grid points, and a value that is not on the grid is pulled
 * onto it by its first step, the result always lies on that grid, and so is a
 * multiple of @p base whenever @p min is one. That is the point: the readout
 * only ever shows values the device can be asked for.
 *
 * Callers that drive a value without an LVGL edit gesture to hook need this
 * directly; widgets handed to app_encoder_accel_attach() get it applied for them.
 *
 * @param  value    Where the value is now. Values outside the range are clamped
 *                  into it first.
 * @param  min      Lowest permitted value.
 * @param  max      Highest permitted value. Not above @p min means no movement.
 * @param  base     Grid spacing, counted from @p min. Below 1 is treated as 1,
 *                  so a device that has no resolution of its own still moves
 *                  in whole units.
 * @param  detents  Detents to apply; sign is direction, zero means no movement.
 * @return The new value, clamped to @p min .. @p max. Note that clamping wins
 *         over the grid, so a limit that is not itself a multiple of @p base is
 *         still reachable exactly.
 */
int32_t app_encoder_accel_apply(int32_t value, int32_t min, int32_t max,
                                int32_t base, int32_t detents);

/**
 * @brief  Scale @p obj's encoder edit steps by shaft speed and device resolution.
 *
 * Attach once, after the widget's range is known. Supports lv_arc and lv_slider
 * and their subclasses; anything else is left alone. Touch and pointer drags are
 * unaffected, since only key events are intercepted.
 *
 * @param  obj   The widget to scale. NULL is ignored.
 * @param  base  Grid spacing for this widget, in its own units: the device's
 *               resolution for a setpoint, 1 for a percentage.
 */
void app_encoder_accel_attach(lv_obj_t *obj, int32_t base);

#ifdef __cplusplus
}
#endif

#endif /* APP_ENCODER_ACCEL_H */
