import { ring } from './geo.js';

export function activate() {
    const pane = app.ui.pane({ title: 'Quick Range Rings', icon: 'radio_button_unchecked' });
    pane.number('spacing', { label: 'Spacing', value: app.storage.get('spacing', 500), min: 10, max: 50000, step: 50, suffix: ' m',
        onChange: (v) => app.storage.set('spacing', v) });
    pane.number('count', { label: 'Rings', value: app.storage.get('count', 4), min: 1, max: 20,
        onChange: (v) => app.storage.set('count', v) });
    pane.button('place', { label: 'Place rings', primary: true, onClick: async () => {
        const at = await app.map.pick('Choose the centre on the map');
        const spacing = pane.get('spacing');
        const lines = Array.from({ length: pane.get('count') }, (_, i) => ({
            name: `${(i + 1) * spacing} m`,
            points: ring(at.lat, at.lon, (i + 1) * spacing),
        }));
        app.map.lines('Rings', lines, { colour: '#facc15', width: 2 });
        app.map.points('Centre', [{ lat: at.lat, lon: at.lon, name: 'Centre', colour: '#facc15' }]);
    } });
    pane.button('clear', { label: 'Clear', onClick: () => { app.map.clear('Rings'); app.map.clear('Centre'); } });
    app.ui.button({ label: 'Rings', icon: 'radio_button_unchecked', onClick: () => pane.show() });
}
