// Current conditions from the Pebble app's `weather/location` plugin source.
const messaging = require('./messaging');

// Must match the WeatherIcon enum in main.c.
const ICON = {
    CLEAR: 0, PARTLY_CLOUDY: 1, CLOUDY: 2, RAIN: 3, RAIN_HEAVY: 4,
    SNOW: 5, RAIN_AND_SNOW: 6, UNKNOWN: 7
};

// The plugin weather vocabulary (`condition_code`) mapped onto the face's icons.
const CONDITION_ICONS = {
    sun: ICON.CLEAR,
    partly_cloudy: ICON.PARTLY_CLOUDY,
    cloudy: ICON.CLOUDY,
    light_rain: ICON.RAIN,
    heavy_rain: ICON.RAIN_HEAVY,
    light_snow: ICON.SNOW,
    heavy_snow: ICON.SNOW,
    rain_and_snow: ICON.RAIN_AND_SNOW
};

// Sent as TEMPERATURE when there is no reading; the watch draws "--".
// Must match NO_TEMP in main.c.
const NO_TEMP = -10000;

// Last envelope, so the watch's refresh request can be answered without
// waiting for the plugin's next update.
let lastEnvelope = null;
let shownData = false;

// The plugin reports the Pebble app's unit (°F or °C). The watch converts to
// the face's own unit setting, so send tenths of a degree Celsius to avoid
// rounding twice.
function toTenthsCelsius(reading) {
    if (!reading || typeof reading.value !== 'number') return NO_TEMP;
    const isC = Boolean(reading.unit) && reading.unit.indexOf('C') !== -1;
    const celsius = isC ? reading.value : (reading.value - 32) * 5 / 9;
    return Math.round(celsius * 10);
}

const iconFor = (code) => (code in CONDITION_ICONS ? CONDITION_ICONS[code] : ICON.UNKNOWN);

function send() {
    if (!lastEnvelope) return;
    const location = lastEnvelope.instances && lastEnvelope.instances[0];
    if (!location) {
        // No saved weather location in the Pebble app: say so rather than
        // leaving the waiting icon up forever.
        messaging.send({ TEMPERATURE: NO_TEMP, WEATHER_ICON: ICON.UNKNOWN, STATUS: 'No weather location' });
        return;
    }
    const p = location.properties || {};
    const code = p.condition_code && p.condition_code.longText;
    shownData = true;
    messaging.send({
        TEMPERATURE: toTenthsCelsius(p.temperature && p.temperature.numericValue),
        WEATHER_ICON: code ? iconFor(code.text) : ICON.UNKNOWN,
        STATUS: ''
    });
}

function subscribe() {
    Pebble.subscribeToSource({
        category: 'weather',
        item: 'location',
        properties: ['temperature', 'condition_code'],
        onData: (envelope) => {
            lastEnvelope = envelope;
            const first = envelope.instances && envelope.instances[0];
            console.log(`Weather plugin ${envelope.pluginUuid} properties: ` +
                (first ? Object.keys(first.properties).join(',') : '(no instances)'));
            send();
        },
        onError: (err) => {
            console.log(`Weather plugin error: ${err.code} ${err.message}`);
            if (!shownData) messaging.send({ STATUS: 'Weather unavailable' });
        }
    });
}

module.exports = { subscribe, send };
