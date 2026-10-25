// Serializes AppMessages to the watch: only one may be in flight at a time,
// and concurrent sendAppMessage calls fail as "busy". A NACKed message is
// dropped; the next plugin update or 30-minute refresh resends current state.
const queue = [];
let sending = false;

function processQueue() {
    if (sending || queue.length === 0) return;
    sending = true;
    const done = () => {
        sending = false;
        processQueue();
    };
    Pebble.sendAppMessage(queue.shift(), done, done);
}

function send(dict) {
    queue.push(dict);
    processQueue();
}

module.exports = { send };
