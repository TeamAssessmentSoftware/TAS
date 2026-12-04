const seen = new Map();

export function activate() {
    const pane = app.ui.pane({ title: 'TAK Contacts', icon: 'groups' });
    pane.hint('Everyone heard over TAK, newest first. Choose one to go to it.');
    pane.label('count', 'Heard', '0');
    pane.list('people', { items: [], height: 220, onSelect: (uid) => {
        const c = seen.get(uid);
        if (c) app.map.goTo(c.lat, c.lon);
    } });
    pane.button('mark', { label: 'Send a marker to TAK', icon: 'add_location_alt', onClick: sendMarker });

    const refresh = () => {
        const list = [...seen.values()].sort((a, b) => b.at - a.at);
        pane.set('count', String(list.length));
        pane.set('people', list.map((c) => ({
            label: c.callsign || c.uid,
            detail: `${c.type} · ${c.via} · ${new Date(c.at).toLocaleTimeString()}`,
            value: c.uid,
        })));
        app.map.points('Heard', list.map((c) => ({ lat: c.lat, lon: c.lon, name: c.callsign || c.uid, colour: '#00e5ff' })));
    };

    app.cot.on((m) => {
        if (m.kind === 'item' && m.type && m.type.startsWith('a-')) {
            seen.set(m.uid, { ...m, at: Date.now() });
            refresh();
        } else if (m.kind === 'delete') {
            seen.delete(m.uid);
            refresh();
        }
    });

    async function sendMarker() {
        const at = await app.map.pick('Choose where the marker goes');
        const xml = app.cot.marker({ callsign: `From ${app.plugin.app}`, lat: at.lat, lon: at.lon, remarks: 'Sent by the TAK Contacts sample plugin' });
        app.ui.notify(app.cot.send(xml) ? 'Marker sent' : 'Not sent: connect to a TAK server or nearby TAK first');
    }

    app.ui.button({ label: 'TAK Contacts', icon: 'groups', onClick: () => pane.show() });
}
