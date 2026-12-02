# encoder-step-scaling

Geschwindigkeitsabhängige Schrittweite für Drehgeber in LVGL-UIs, wie beim Mausrad: Langsam gedreht bewegt eine Rastung den Wert um einen Rasterpunkt, schnell oder anhaltend gedreht um bis zu zehn. Der Wert bleibt immer auf dem Raster, das der Aufrufer vorgibt.

**[Live-Demo mit dem Mausrad ausprobieren](https://itsjute.github.io/encoder-step-scaling/)**

GitHub führt in einem README kein JavaScript aus, deshalb liegt die Demo als eigene Seite unter [`docs/index.html`](docs/index.html). Lokal reicht es, die Datei im Browser zu öffnen. Die Demo ist eine Eins-zu-eins-Portierung des C-Codes mit denselben Konstanten. Eine Raste des Mausrads (100 px `deltaY`) zählt als eine Rastung.

![Schrittweite einer Rastung: tier aus dt, floor aus streak, Gain ist das Maximum, Gain ergibt Rasterpunkte](docs/step-scaling.svg)

## Dateien

| Datei | Inhalt |
| --- | --- |
| `App/Inc/app_encoder_accel.h` | Schnittstelle |
| `App/Src/app_encoder_accel.c` | Implementierung |
| `docs/index.html` | Interaktive Demo |
| `docs/step-scaling.svg` | Grafik oben |

## Voraussetzungen

- LVGL 9 (entwickelt mit 9.5.0), mit `LV_USE_ARC` und `LV_USE_SLIDER` aktiviert.
- `lv_tick_get()` zählt Millisekunden.
- Alle Funktionen laufen im LVGL-Thread.
- Ein Drehgeber pro System: Der Messzustand ist eine einzige modulweite Variable.

## Einbau

1. Beide Dateien ins Projekt übernehmen.
2. Im LVGL-Read-Callback des Encoders **bei jedem Aufruf** `app_encoder_accel_observe()` aufrufen, bevor LVGL die Rastungen verarbeitet. Die Rastungszahl wird unverändert an LVGL weitergegeben.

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

   `adjusting` ist wahr, wenn die Rastungen einen Wert verändern, und falsch, wenn sie nur den Fokus bewegen. Bei `false` wird der Zustand zurückgesetzt, damit schnelles Drehen in der Navigation keinen Eintrag überspringt.

3. Den Wert entweder über ein Widget oder direkt verändern:

   - **`lv_slider` oder `lv_arc` (auch Unterklassen):** einmal nach dem Setzen des Bereichs `app_encoder_accel_attach(obj, base)` aufrufen. Das Widget muss im Edit-Modus einer LVGL-Gruppe pro Rastung ein `LV_EVENT_KEY` mit `LV_KEY_RIGHT`/`LV_KEY_UP` oder `LV_KEY_LEFT`/`LV_KEY_DOWN` erhalten. Touch- und Zeiger-Bedienung bleiben unverändert.

     ```c
     lv_slider_set_range(slider, 0, 100);
     app_encoder_accel_attach(slider, 1);
     ```

   - **Eigene Wertverwaltung:** pro Batch von Rastungen `value = app_encoder_accel_apply(value, min, max, base, detents);` aufrufen, nachdem `observe()` für denselben Batch gelaufen ist.

`base` ist der Rasterabstand in den Einheiten des Werts, zum Beispiel `1` für Prozent oder `10` für einen Sollwert, der in Zehnern spezifiziert ist.

## Algorithmus

### Zustand

| Feld | Startwert | Bedeutung |
| --- | ---: | --- |
| `last_tick` | 0 | Zeit der letzten Rastung in ms. `0` bedeutet: keine vorherige Rastung. |
| `last_dir` | 0 | Richtung der letzten Rastung, `+1` oder `-1`. |
| `streak` | 0 | Anzahl aufeinanderfolgender Rastungen in derselben Richtung, maximal 255. |
| `gain` | 1 | Gain der letzten Rastung: 1, 2, 4 oder 8. |

### Konstanten

| Name | Wert |
| --- | ---: |
| `ACCEL_IDLE_MS` | 180 ms |
| `ACCEL_DT_X2_MS` | 110 ms |
| `ACCEL_DT_X4_MS` | 65 ms |
| `ACCEL_DT_X8_MS` | 35 ms |
| `ACCEL_STREAK_X2` | 4 |
| `ACCEL_STREAK_X4` | 10 |
| `ACCEL_STREAK_X8` | 18 |

`tier(dt)`: `dt < 35` ergibt 8, `dt < 65` ergibt 4, `dt < 110` ergibt 2, sonst 1.

`floor(streak)`: `streak ≥ 18` ergibt 8, `streak ≥ 10` ergibt 4, `streak ≥ 4` ergibt 2, sonst 1.

`multiplier(gain)`: Gain 1 ergibt 1, Gain 2 ergibt 2, Gain 4 ergibt 5, Gain 8 ergibt 10 Rasterpunkte pro Rastung.

### `app_encoder_accel_observe(raw_diff, adjusting)`

1. `adjusting` ist falsch: Zustand auf die Startwerte setzen, fertig.
2. `raw_diff` ist 0: fertig, Zustand unverändert.
3. `dir = Vorzeichen(raw_diff)`, `now = lv_tick_get()`.
4. Für jede der `|raw_diff|` Rastungen, mit Index `i` ab 0:
   - `dt` ist 181, wenn `last_tick` gleich 0 ist. Sonst ist `dt` bei `i = 0` die seit `last_tick` vergangene Zeit und bei `i ≥ 1` gleich 17 (`35 / 2`, ganzzahlig).
   - `streak` wird 1, wenn `dir ≠ last_dir` oder `last_tick = 0` oder `dt > 180`. Sonst wird `streak` um 1 erhöht, höchstens bis 255.
   - `last_dir = dir`, `last_tick = now`.
   - `gain = max(tier(dt), floor(streak))`.

`dt = 180` setzt nicht zurück, ab `dt = 181` schon.

### Wirksamer Gain

Ist `last_tick` gleich 0 oder sind seit `last_tick` mehr als 180 ms vergangen, gilt Gain 1. Sonst gilt der gespeicherte `gain`.

### `app_encoder_accel_apply(value, min, max, base, detents)`

1. `detents = 0` oder `max ≤ min`: `value` unverändert zurückgeben, ohne Begrenzung.
2. `grid = base`, wenn `base > 1`, sonst `grid = 1`.
3. `steps = detents × multiplier(wirksamer Gain)`.
4. `offset = clamp(value, min, max) − min`.
5. `cell = floor(offset / grid)`, wenn `steps > 0`. Sonst `cell = ceil(offset / grid)`.
6. `target = min + (cell + steps) × grid`, gerechnet in 64 Bit.
7. Ergebnis: `min`, wenn `target ≤ min`. `max`, wenn `target ≥ max`. Sonst `target`.

Die Rasterpunkte sind `min + k × grid`. Ein Wert, der nicht auf dem Raster liegt, landet mit dem ersten Schritt auf dem nächsten Rasterpunkt in Drehrichtung. `min` und `max` sind immer erreichbar, auch wenn sie selbst nicht auf dem Raster liegen.

### `app_encoder_accel_attach(obj, base)`

Registriert einen `LV_EVENT_KEY`-Callback mit `base` als User-Data. `obj = NULL` wird ignoriert. Der Callback:

1. Bestimmt `dir`: `+1` bei `LV_KEY_RIGHT` oder `LV_KEY_UP`, `-1` bei `LV_KEY_LEFT` oder `LV_KEY_DOWN`. Andere Tasten: fertig.
2. Liest `min`, `max` und `value` aus dem `lv_arc` oder `lv_slider`. Andere Widgets: fertig.
3. Der Callback läuft nach dem Klassen-Handler des Widgets. Der hat den Wert schon um `dir` verschoben und `LV_EVENT_VALUE_CHANGED` gesendet. Darum wird von `value − dir` aus gerechnet: `target = apply(value − dir, min, max, base, dir)`.
4. `target = value`: fertig.
5. Sonst `target` setzen (Slider ohne Animation) und `LV_EVENT_VALUE_CHANGED` senden.

Pro Rastung erhält ein angehängtes Widget also zwei `LV_EVENT_VALUE_CHANGED`: einen vom Widget mit dem um 1 verschobenen Wert und einen mit dem Endwert. Der zweite entfällt, wenn der Endwert dem Wert nach dem Klassen-Handler entspricht.

## Beispiel

Sollwert 0 bis 5000, `base = 10`, aktueller Wert 2000. Die vorige Rastung in derselben Richtung lag 50 ms zurück, es ist die fünfte Rastung in Folge.

- `tier(50) = 4`, `floor(5) = 2`, `gain = 4`, `multiplier(4) = 5`.
- `steps = 1 × 5 = 5`, `offset = 2000`, `cell = 200`.
- `target = 0 + (200 + 5) × 10 = 2050`.
