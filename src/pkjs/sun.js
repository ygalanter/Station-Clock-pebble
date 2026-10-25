// Sunrise/sunset for the phone's position, sent to the watch as local
// minutes-of-day so it can switch sun/moon on time without the phone.
const messaging = require('./messaging');

// Sun position after the NOAA/suncalc formulas.
const RAD = Math.PI / 180;
const J1970 = 2440588;
const J2000 = 2451545;
const J0 = 0.0009;
const OBLIQUITY = RAD * 23.4397;
const SUN_ALTITUDE = RAD * -0.833;

const toJulianDays = (date) => date.valueOf() / 86400000 - 0.5 + J1970 - J2000;
const fromJulian = (j) => new Date((j + 0.5 - J1970) * 86400000);
const minuteOfDay = (date) => date.getHours() * 60 + date.getMinutes();

// Returns local minutes-of-day for sunrise and sunset on `date`'s day; polar
// day is {0, 1440}, polar night {0, 0}.
function sunTimes(date, lat, lng) {
    const lw = RAD * -lng;
    const phi = RAD * lat;
    const n = Math.round(toJulianDays(date) - J0 - lw / (2 * Math.PI));
    const ds = J0 + lw / (2 * Math.PI) + n;
    const M = RAD * (357.5291 + 0.98560028 * ds);
    const C = RAD * (1.9148 * Math.sin(M) + 0.02 * Math.sin(2 * M) + 0.0003 * Math.sin(3 * M));
    const L = M + C + RAD * 102.9372 + Math.PI;
    const dec = Math.asin(Math.sin(OBLIQUITY) * Math.sin(L));
    const transit = (a) => J2000 + a + 0.0053 * Math.sin(M) - 0.0069 * Math.sin(2 * L);

    const cosW = (Math.sin(SUN_ALTITUDE) - Math.sin(phi) * Math.sin(dec)) /
                 (Math.cos(phi) * Math.cos(dec));
    if (cosW < -1) return { rise: 0, set: 1440 };
    if (cosW > 1) return { rise: 0, set: 0 };

    const jNoon = transit(ds);
    const jSet = transit(J0 + (Math.acos(cosW) + lw) / (2 * Math.PI) + n);
    const jRise = jNoon - (jSet - jNoon);
    return { rise: minuteOfDay(fromJulian(jRise)), set: minuteOfDay(fromJulian(jSet)) };
}

const getPosition = () => new Promise((resolve, reject) => {
    navigator.geolocation.getCurrentPosition(resolve, reject,
        { timeout: 15000, maximumAge: 3600000 });
});

function lastKnownPosition() {
    const lat = parseFloat(localStorage.getItem('last_lat'));
    const lng = parseFloat(localStorage.getItem('last_lng'));
    return (isNaN(lat) || isNaN(lng)) ? null : { lat, lng };
}

// Uses the phone's position (Location is already held for weather/*); falls
// back to the last known one so a failed fix still yields sane times.
function update() {
    return getPosition()
        .then((pos) => {
            const here = { lat: pos.coords.latitude, lng: pos.coords.longitude };
            localStorage.setItem('last_lat', String(here.lat));
            localStorage.setItem('last_lng', String(here.lng));
            return here;
        }, (err) => {
            console.log(`Geo error: ${err.message}`);
            return lastKnownPosition();
        })
        .then((here) => {
            if (!here) return;
            const noon = new Date();
            noon.setHours(12, 0, 0, 0);
            const times = sunTimes(noon, here.lat, here.lng);
            messaging.send({ SUN_RISE: times.rise, SUN_SET: times.set });
        });
}

module.exports = { update, sunTimes };
