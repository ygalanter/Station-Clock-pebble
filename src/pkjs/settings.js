// User settings from the Clay page. The watch persists and applies them
// (units, battery bar, tracking timeout), so the phone only forwards them.
const messaging = require('./messaging');

const BOOL_KEYS = ['TEMP_UNIT_IS_F', 'DIST_UNIT_IS_MI', 'SHOW_BATTERY'];

// Stores the settings from Clay's webviewclosed response and returns the
// AppMessage dict for the watch. Throws on a malformed response.
function saveFromClay(response) {
    const raw = JSON.parse(decodeURIComponent(response));
    const flat = {};
    Object.keys(raw).forEach((key) => {
        const value = raw[key];
        flat[key] = (value && typeof value === 'object') ? value.value : value;
    });
    // Clay re-reads this to pre-fill the page next time it opens.
    localStorage.setItem('clay-settings', JSON.stringify(flat));

    const dict = {};
    BOOL_KEYS.forEach((key) => {
        if (key in flat) dict[key] = flat[key] ? 1 : 0;
    });
    if ('HEALTH_DISPLAY_TIMEOUT' in flat) {
        // Blank input means "disabled".
        dict.HEALTH_DISPLAY_TIMEOUT = parseInt(flat.HEALTH_DISPLAY_TIMEOUT, 10) || 0;
    }
    return dict;
}

const send = (dict) => messaging.send(dict);

module.exports = { saveFromClay, send };
