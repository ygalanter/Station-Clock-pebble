# Station Clock (Pebble Watchface)

Station Clock is a Pebble watchface for Pebble Time 2 (`emery`) with a split-panel retro station-display layout.

## Features

- Main screen:
  - Large digital time (12h/24h based on system setting)
  - Weather icon + temperature, read from the Pebble app's [weather plugin](https://developer.repebble.com/guides/plugins) (no API key, no network access), with a sun or moon based on locally computed sunrise/sunset
  - Weekday + date
- Tracking screen:
  - Steps
  - Distance walked
  - Active minutes
  - Calories
- Optional battery indicator: thin colored line along the top edge of the screen
  - Width shrinks as battery discharges
  - Color changes by charge level: green (100–75%), yellow (75–50%), orange (50–25%), red (25–0%)
- Tap anywhere to switch between screens
  - Includes tap debounce (2 seconds) to prevent accidental rapid toggles
- Optional auto-return timeout from tracking screen back to main screen
- Persistent settings:
  - Temperature unit: Fahrenheit or Celsius
  - Distance unit: Miles or Kilometers
  - Tracking timeout (seconds, `0` disables auto-return)

## Requirements

- Pebble mobile app v1.15+ with plugins enabled: **Settings → Debug → Show debug options → Use experimental plugins**. Plugins are a preview; don't publish plugin-based apps to the appstore yet.
- Accept the **Location** permission prompt when installing the watchface.
- Weather location is the first saved location in the Pebble app's weather settings.

Without plugins the watch shows "Plugins required" in the temperature cell.

## Weather Behavior

- Weather source: the Pebble app's `weather/location` plugin source (`temperature`, `condition_code`)
- Updates are pushed by the plugin whenever the Pebble app refreshes its weather (about every 15 minutes); the face doesn't fetch anything itself
- Temperature is converted from the Pebble app's unit to the face's own `Use Fahrenheit` setting; a missing reading shows `--`
- Day/night: sunrise/sunset are computed on the phone from its position (NOAA formulas), persisted on the watch and re-evaluated every minute, so the sun/moon switches on time even while disconnected
- Every 30 minutes the watch asks the phone to refresh sunrise/sunset and re-send the last reading

### Known limitations

- The plugin's condition vocabulary is `sun`, `partly_cloudy`, `cloudy`, `light_rain`, `heavy_rain`, `light_snow`, `heavy_snow`, `rain_and_snow`, `unknown`: there is no fog or thunderstorm icon any more, and light and heavy snow share one icon. `rain_and_snow` uses the ice icon.
- Temperature units in the plugin follow the Pebble app's imperial units setting; the face converts, so this only matters when reading logs.
- The emulator has no plugin host, so it can't show live weather.

## Settings

Settings are provided via Clay (`src/pkjs/config.json`) and are persisted on-watch.

- `Use Fahrenheit` (`TEMP_UNIT_IS_F`)
- `Use Miles` (`DIST_UNIT_IS_MI`)
- `Show Battery` (`SHOW_BATTERY`, off by default)
- `Tracking Timeout` (`HEALTH_DISPLAY_TIMEOUT`, 0-300 seconds)

## Build and Run

Prerequisites:

- Pebble SDK 3.x
- Node.js
- Pebble CLI available in `PATH`

Install dependencies:

```bash
npm install
```

Build:

```bash
pebble build
```

Install to emulator:

```bash
pebble install --emulator emery
```

Take screenshot (optional):

```bash
pebble screenshot --no-open --emulator emery /tmp/station_clock.png
```

## Project Structure

- `src/c/main.c`: Watchface UI, rendering, health data, view switching, AppMessage handling
- `src/pkjs/`: PKJS as ES2015 CommonJS modules (the SDK's webpack 1 rejects newer syntax such as async/await, `?.`, `??`, object spread):
  - `index.js`: wiring (Clay, `ready` / `appmessage` / settings listeners, plugin availability check)
  - `messaging.js`: AppMessage queue, one message in flight at a time
  - `settings.js`: forwards Clay settings to the watch
  - `weather.js`: weather plugin subscription, `condition_code` → icon mapping, unit conversion
  - `sun.js`: sunrise/sunset from the phone's position
- `src/pkjs/config.json`: Clay settings UI
- `resources/images/glyphs/`: Bitmap glyphs used for all text rendering
- `resources/images/Weather/`: Weather icons
- `resources/images/Tracking/`: Tracking screen icons

## Notes

- Target platform is currently `emery` only (Pebble Time 2).
- Text rendering is bitmap-glyph based; the only system-font text is the "Plugins required" status.
- Permissions: `Location` only (`usesPermissions`); `pebble build` marks the pbw `manifestVersion: 2` so the phone app applies them.
