// PKJS entry point: wires the watch, the Clay settings page and the Pebble
// app's weather plugin together. Kept to ES2015: the SDK's webpack 1 parser
// rejects newer syntax (async/await, ?., ??, object spread, **).
const Clay = require('@rebble/clay');
const clayConfig = require('./config.json');
const messaging = require('./messaging');
const settings = require('./settings');
const weather = require('./weather');
const sun = require('./sun');

const clay = new Clay(clayConfig, null, { autoHandleEvents: false });

const pluginsAvailable = () => typeof Pebble.subscribeToSource === 'function';

Pebble.addEventListener('ready', () => {
    sun.update();
    if (!pluginsAvailable()) {
        console.log('Pebble.subscribeToSource missing: plugins unavailable');
        messaging.send({ STATUS: 'Plugins required' });
        return;
    }
    weather.subscribe();
});

// The watch asks every 30 minutes; weather arrives by subscription, so this
// only refreshes the sun times and re-sends the last reading.
Pebble.addEventListener('appmessage', (e) => {
    if (e.payload && e.payload.REQUEST_WEATHER) {
        sun.update();
        weather.send();
    }
});

Pebble.addEventListener('showConfiguration', () => {
    Pebble.openURL(clay.generateUrl());
});

Pebble.addEventListener('webviewclosed', (e) => {
    if (!e || !e.response) return;
    try {
        settings.send(settings.saveFromClay(e.response));
    } catch (ex) {
        console.log(`Settings error: ${ex}`);
    }
});
