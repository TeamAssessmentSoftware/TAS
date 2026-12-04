const R = 6371008.8;
const rad = Math.PI / 180;

export function destination(lat, lon, bearing, metres) {
    const d = metres / R;
    const b = bearing * rad;
    const p1 = lat * rad;
    const p2 = Math.asin(Math.sin(p1) * Math.cos(d) + Math.cos(p1) * Math.sin(d) * Math.cos(b));
    const l2 = lon * rad + Math.atan2(Math.sin(b) * Math.sin(d) * Math.cos(p1), Math.cos(d) - Math.sin(p1) * Math.sin(p2));
    return [p2 / rad, ((l2 / rad + 540) % 360) - 180];
}

export function ring(lat, lon, metres, steps = 72) {
    return Array.from({ length: steps + 1 }, (_, i) => destination(lat, lon, (360 * i) / steps, metres));
}
