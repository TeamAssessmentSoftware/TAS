const compass = (deg) => ['N', 'NE', 'E', 'SE', 'S', 'SW', 'W', 'NW'][Math.round(deg / 45) % 8];

export function activate() {
    const pane = app.ui.pane({ title: 'Weather at a Point', icon: 'air' });
    pane.hint('Pick a point to read the weather there now.');
    pane.label('where', 'Place', '-');
    pane.label('wind', 'Wind', '-');
    pane.label('gusts', 'Gusts', '-');
    pane.label('temp', 'Temperature', '-');
    pane.button('pick', { label: 'Pick a point', icon: 'my_location', primary: true, onClick: pick });

    async function pick() {
        const at = await app.map.pick('Choose where you want the weather');
        pane.set('where', `${at.lat.toFixed(4)}, ${at.lon.toFixed(4)}`);
        app.map.points('Weather', [{ lat: at.lat, lon: at.lon, name: 'Weather here', colour: '#38bdf8' }]);
        const url = `https://api.open-meteo.com/v1/forecast?latitude=${at.lat}&longitude=${at.lon}` +
            '&current=temperature_2m,wind_speed_10m,wind_gusts_10m,wind_direction_10m&wind_speed_unit=ms';
        try {
            const r = await app.net.fetch(url);
            if (!r.ok) throw new Error(`Open-Meteo answered ${r.status}`);
            const now = r.json().current;
            pane.set('wind', `${now.wind_speed_10m} m/s from ${compass(now.wind_direction_10m)}`);
            pane.set('gusts', `${now.wind_gusts_10m} m/s`);
            pane.set('temp', `${now.temperature_2m} °C`);
        } catch (e) {
            app.ui.notify(`No weather: ${e.message || e}`);
        }
    }

    app.ui.button({ label: 'Weather', icon: 'air', tooltip: 'Weather at a point', onClick: () => pane.show() });
}
