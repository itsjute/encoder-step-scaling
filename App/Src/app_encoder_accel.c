/**
 * @file    app_encoder_accel.c
 * @brief   Shaft-speed measurement and range-aware edit step scaling.
 *
 * Speed grading (mouse-wheel style):
 *   1. Measure dt since the previous same-direction detent.
 *   2. Map dt to a base gain (faster spin -> larger steps).
 *   3. Raise a floor from consecutive same-direction detents so a long
 *      continuous turn accelerates even if the instantaneous rate varies.
 *   4. Reset on direction change or idle pause.
 *
 * Only measured when the detents are going to move a value, so focus navigation
 * stays 1:1 however hard the shaft is spun.
 */

#include "app_encoder_accel.h"

/** Pause that ends a spin and returns to the slow end of the ramp. */
#define ACCEL_IDLE_MS 180U

/** Inter-detent thresholds for the velocity tiers (ms). */
#define ACCEL_DT_X2_MS 110U
#define ACCEL_DT_X4_MS  65U
#define ACCEL_DT_X8_MS  35U

/** Streak lengths that raise the minimum gain during a sustained turn. */
#define ACCEL_STREAK_X2  4U
#define ACCEL_STREAK_X4 10U
#define ACCEL_STREAK_X8 18U

/** Top of the ramp. The tiers above have to end here. */
#define ACCEL_GAIN_MAX   8U

typedef struct
{
    uint32_t last_tick;
    int8_t   last_dir;
    uint8_t  streak;
    uint8_t  gain;
} AccelState_t;

static AccelState_t accel;

static void accel_reset(void)
{
    accel.last_tick = 0U;
    accel.last_dir  = 0;
    accel.streak    = 0U;
    accel.gain      = 1U;
}

static uint8_t gain_from_dt(uint32_t dt_ms)
{
    if (dt_ms < ACCEL_DT_X8_MS)
    {
        return 8U;
    }
    if (dt_ms < ACCEL_DT_X4_MS)
    {
        return 4U;
    }
    if (dt_ms < ACCEL_DT_X2_MS)
    {
        return 2U;
    }
    return 1U;
}

static uint8_t floor_from_streak(uint8_t streak)
{
    if (streak >= ACCEL_STREAK_X8)
    {
        return 8U;
    }
    if (streak >= ACCEL_STREAK_X4)
    {
        return 4U;
    }
    if (streak >= ACCEL_STREAK_X2)
    {
        return 2U;
    }
    return 1U;
}

/**
 * @brief Grade one detent and update the streak and last-tick state.
 */
static uint8_t observe_one(int8_t dir, uint32_t now, uint32_t dt_ms)
{
    if ((dir != accel.last_dir) || (accel.last_tick == 0U) || (dt_ms > ACCEL_IDLE_MS))
    {
        accel.streak = 1U;
    }
    else
    {
        if (accel.streak < 255U)
        {
            accel.streak = (uint8_t)(accel.streak + 1U);
        }
    }

    accel.last_dir  = dir;
    accel.last_tick = now;

    const uint8_t from_dt     = gain_from_dt(dt_ms);
    const uint8_t from_streak = floor_from_streak(accel.streak);
    return (from_dt > from_streak) ? from_dt : from_streak;
}

/** The gain measured for the most recent detent, or 1 once the spin has lapsed. */
static uint8_t accel_gain(void)
{
    if ((accel.last_tick == 0U) || (lv_tick_elaps(accel.last_tick) > ACCEL_IDLE_MS))
    {
        return 1U;
    }

    return (accel.gain > 0U) ? accel.gain : 1U;
}

/**
 * Grid points one detent covers at the given gain.
 *
 * A 1-2-5-10 series rather than the gain itself: these are the increments people
 * count in, and every one of them divides ten, so the coarse end lands on the
 * same values the fine end can reach.
 */
static int32_t multiplier_for(uint8_t gain)
{
    switch (gain)
    {
        case 8U:  return 10;
        case 4U:  return 5;
        case 2U:  return 2;
        default:  return 1;
    }
}

int32_t app_encoder_accel_apply(int32_t value, int32_t min, int32_t max,
                                int32_t base, int32_t detents)
{
    if ((detents == 0) || (max <= min))
    {
        return value;
    }

    const int32_t grid = (base > 1) ? base : 1;
    const int32_t steps = detents * multiplier_for(accel_gain());
    const int32_t offset = LV_CLAMP(min, value, max) - min;

    /* Truncating division is a floor here, because the offset cannot be negative.
     * Going up counts from the grid point at or below the value and going down
     * from the one at or above it, so a value that is off the grid is pulled onto
     * it by its first step instead of carrying the remainder along for ever. */
    const int32_t cell = (steps > 0) ? (offset / grid)
                                     : ((offset + grid - 1) / grid);

    /* Widened because a long spin at the coarse end can multiply well past the
     * range, and only the clamp below is meant to stop it. */
    const int64_t target = (int64_t)min + (((int64_t)cell + steps) * grid);

    if (target <= (int64_t)min)
    {
        return min;
    }
    if (target >= (int64_t)max)
    {
        return max;
    }

    return (int32_t)target;
}

static void edit_key_cb(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target_obj(e);
    const uint32_t key = lv_event_get_key(e);
    int32_t dir;

    if ((key == LV_KEY_RIGHT) || (key == LV_KEY_UP))
    {
        dir = 1;
    }
    else if ((key == LV_KEY_LEFT) || (key == LV_KEY_DOWN))
    {
        dir = -1;
    }
    else
    {
        return;
    }

    const bool is_arc = lv_obj_has_class(obj, &lv_arc_class);
    int32_t min;
    int32_t max;
    int32_t value;

    if (is_arc)
    {
        min   = lv_arc_get_min_value(obj);
        max   = lv_arc_get_max_value(obj);
        value = lv_arc_get_value(obj);
    }
    else if (lv_obj_has_class(obj, &lv_slider_class))
    {
        min   = lv_slider_get_min_value(obj);
        max   = lv_slider_get_max_value(obj);
        value = lv_slider_get_value(obj);
    }
    else
    {
        return;
    }

    /* Runs after the widget's own class handler, which has already moved the
     * value by its single unit and sent its own value-changed event. That unit is
     * undone here so the step is measured from where the user actually was, which
     * is also what lets the result be snapped onto the grid. At either end of the
     * range the clamp inside apply() turns the whole thing into nothing. */
    const int32_t base = (int32_t)(intptr_t)lv_event_get_user_data(e);
    const int32_t target = app_encoder_accel_apply(value - dir, min, max, base, dir);

    if (target == value)
    {
        return;
    }

    if (is_arc)
    {
        lv_arc_set_value(obj, target);
    }
    else
    {
        lv_slider_set_value(obj, target, LV_ANIM_OFF);
    }

    lv_obj_send_event(obj, LV_EVENT_VALUE_CHANGED, NULL);
}

void app_encoder_accel_observe(int16_t raw_diff, bool adjusting)
{
    if (!adjusting)
    {
        accel_reset();
        return;
    }

    if (raw_diff == 0)
    {
        return;
    }

    const int8_t dir = (raw_diff > 0) ? 1 : -1;
    const int32_t detents = (raw_diff > 0) ? (int32_t)raw_diff : -(int32_t)raw_diff;
    const uint32_t now = lv_tick_get();

    for (int32_t i = 0; i < detents; i++)
    {
        uint32_t dt_ms;

        if (accel.last_tick == 0U)
        {
            dt_ms = ACCEL_IDLE_MS + 1U;
        }
        else if (i == 0)
        {
            dt_ms = lv_tick_elaps(accel.last_tick);
        }
        else
        {
            /* Further detents in the same read arrived within one LVGL period;
             * treat them as a fast burst so the spin keeps accelerating. */
            dt_ms = ACCEL_DT_X8_MS / 2U;
        }

        accel.gain = observe_one(dir, now, dt_ms);
    }
}

void app_encoder_accel_attach(lv_obj_t *obj, int32_t base)
{
    if (obj != NULL)
    {
        /* Carried as the callback's user data rather than kept in a table: there
         * is exactly one grid per attached widget and it never changes. */
        lv_obj_add_event_cb(obj, edit_key_cb, LV_EVENT_KEY, (void *)(intptr_t)base);
    }
}
