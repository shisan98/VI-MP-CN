// The microphone and the webcam of a resource page (cli/src/nui_media.rs): tells the helper which tracks still run, so
// the player's sign goes off when the page stops them, and stops them when the player takes the permission back.
(function () {
    const devices = navigator.mediaDevices, ROOT = 'http://nui.localhost';
    if (!devices || typeof devices.getUserMedia !== 'function') return;
    const own = devices.getUserMedia.bind(devices), stop = MediaStreamTrack.prototype.stop;
    const live = new Set();
    let timer = null, said = '';
    function report(always) {
        for (const t of live) if (t.readyState === 'ended') live.delete(t);
        const mic = [...live].some(t => t.kind === 'audio'), cam = [...live].some(t => t.kind === 'video');
        if (always || said !== mic + ',' + cam) {
            said = mic + ',' + cam;
            window.parent.postMessage({ __vimpMedia: 1, mic, cam }, ROOT);
        }
        // track.stop() fires no event.
        if (live.size && timer === null) timer = setInterval(() => report(false), 300);
        else if (!live.size && timer !== null) { clearInterval(timer); timer = null; }
    }
    devices.getUserMedia = function (constraints) {
        return own(constraints).then(stream => {
            stream.getTracks().forEach(t => live.add(t));
            report(true);
            return stream;
        }, error => { report(true); throw error; });
    };
    // A clone keeps the device open after the first track stops.
    const cloneTrack = MediaStreamTrack.prototype.clone, cloneStream = MediaStream.prototype.clone;
    MediaStreamTrack.prototype.clone = function () {
        const copy = cloneTrack.call(this);
        if (live.has(this)) live.add(copy);
        return copy;
    };
    MediaStream.prototype.clone = function () {
        const kinds = new Set(this.getTracks().filter(t => live.has(t)).map(t => t.kind)), copy = cloneStream.call(this);
        copy.getTracks().forEach(t => { if (kinds.has(t.kind)) live.add(t); });
        return copy;
    };
    window.addEventListener('message', e => {
        if (e.source !== window.parent || e.origin !== ROOT || !e.data || e.data.__vimpMediaStop !== 1) return;
        e.stopImmediatePropagation();
        for (const t of live) {
            if (t.kind !== 'audio' || t.readyState === 'ended') continue;
            stop.call(t);
            t.dispatchEvent(new Event('ended')); // as when a device is unplugged: the page can say the call ended
        }
        report(true);
    }, true);
})();
