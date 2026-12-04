(function (host, g) {
    'use strict';
    const API_LEVEL = 4;
    const J = (v) => JSON.stringify(v === undefined ? null : v);
    const call = (op, args) => {
        const out = host(op, J(args === undefined ? null : args));
        const r = typeof out === 'string' && out.length ? JSON.parse(out) : [true, null];
        if (!Array.isArray(r) || r[0] !== true) {
            throw new Error(Array.isArray(r) ? String(r[1]) : `${op} failed`);
        }
        return r[1];
    };
    const fns = new Map();
    let nextFn = 0;
    const fn = (f) => {
        if (typeof f !== 'function') return null;
        nextFn += 1;
        fns.set(nextFn, f);
        return nextFn;
    };
    const wire = (o) => {
        if (o === undefined || o === null) return {};
        if (typeof o !== 'object') return o;
        const out = Array.isArray(o) ? [] : {};
        for (const [k, v] of Object.entries(o)) {
            out[k] = typeof v === 'function' ? { $fn: fn(v) } : v;
        }
        return out;
    };
    const pending = new Map();
    let nextPromise = 0;
    const promise = (op, args) => new Promise((resolve, reject) => {
        nextPromise += 1;
        const id = nextPromise;
        pending.set(id, [resolve, reject]);
        try {
            call(op, { ...(args || {}), $promise: id });
        } catch (e) {
            pending.delete(id);
            reject(e);
        }
    });
    Object.defineProperty(g, '__hostDispatch', {
        value: (id, json) => {
            const f = fns.get(id);
            if (!f) return undefined;
            const args = JSON.parse(json);
            const r = f(...(Array.isArray(args) ? args : [args]));
            if (r && typeof r.then === 'function') r.then(undefined, (e) => log('error')(e));
            return undefined;
        },
    });
    Object.defineProperty(g, '__hostSettle', {
        value: (id, ok, json) => {
            const p = pending.get(id);
            if (!p) return;
            pending.delete(id);
            const v = JSON.parse(json);
            if (ok) p[0](v);
            else p[1](v instanceof Error ? v : new Error(String(v)));
        },
    });
    Object.defineProperty(g, '__hostRelease', {
        value: (id) => { fns.delete(id); },
    });
    Object.defineProperty(g, '__hostServe', {
        value: (id, argsJson, req) => {
            const f = fns.get(id);
            Promise.resolve()
                .then(() => {
                    if (!f) throw new Error('the service has gone');
                    return f(...JSON.parse(argsJson));
                })
                .then(
                    (v) => call('bus.reply', { req, ok: true, value: v === undefined ? null : v }),
                    (e) => call('bus.reply', { req, ok: false, value: String((e && e.message) || e) }),
                );
        },
    });
    const fmt = (a) => a.map((v) => {
        if (typeof v === 'string') return v;
        if (v instanceof Error) return v.stack ? `${v}\n${v.stack}` : String(v);
        try { return JSON.stringify(v); } catch (e) { return String(v); }
    }).join(' ');
    const log = (level) => (...a) => call('log', { level, text: fmt(a) });
    g.console = Object.freeze({
        log: log('info'), info: log('info'), debug: log('info'), warn: log('warn'), error: log('error'),
    });
    g.setTimeout = (f, ms, ...args) => call('timer.start', { fn: fn(() => f(...args)), ms: Number(ms) || 0, repeat: false });
    g.setInterval = (f, ms, ...args) => call('timer.start', { fn: fn(() => f(...args)), ms: Number(ms) || 0, repeat: true });
    g.clearTimeout = (id) => { if (id) call('timer.stop', { id: Number(id) }); };
    g.clearInterval = g.clearTimeout;
    const handle = (op, id) => Object.freeze({ off: () => { if (id) call(op, { id }); } });

    const pane = (o = {}) => {
        const id = call('ui.pane', { title: String(o.title ?? ''), icon: String(o.icon ?? 'extension') });
        const api = {};
        const add = (kind, wid, opts) => { call('pane.add', { pane: id, kind, id: String(wid ?? ''), options: wire(opts) }); return api; };
        Object.assign(api, {
            heading: (t) => add('heading', '', { text: String(t ?? '') }),
            hint: (t) => add('hint', '', { text: String(t ?? '') }),
            separator: () => add('separator', '', {}),
            label: (wid, caption, value) => add('label', wid, { caption: String(caption ?? ''), value: String(value ?? '') }),
            text: (wid, opts) => add('text', wid, opts),
            number: (wid, opts) => add('number', wid, opts),
            select: (wid, opts) => add('select', wid, opts),
            check: (wid, opts) => add('check', wid, opts),
            button: (wid, opts) => add('button', wid, opts),
            list: (wid, opts) => add('list', wid, opts),
            progress: (wid, opts) => add('progress', wid, opts),
            image: (wid, opts) => add('image', wid, opts),
            set: (wid, v) => { call('pane.set', { pane: id, id: String(wid), value: v === undefined ? null : v }); return api; },
            get: (wid) => call('pane.get', { pane: id, id: String(wid) }),
            enable: (wid, on) => { call('pane.flag', { pane: id, id: String(wid), flag: 'enabled', on: on !== false }); return api; },
            visible: (wid, on) => { call('pane.flag', { pane: id, id: String(wid), flag: 'visible', on: on !== false }); return api; },
            setTitle: (t) => { call('pane.title', { pane: id, title: String(t) }); return api; },
            clear: () => { call('pane.clear', { pane: id }); return api; },
            show: () => { call('pane.show', { pane: id }); return api; },
        });
        return Object.freeze(api);
    };
    const button = (o = {}) => {
        const id = call('ui.button', {
            label: String(o.label ?? ''), icon: String(o.icon ?? ''), tooltip: String(o.tooltip ?? ''), fn: fn(o.onClick),
        });
        const set = (prop, value) => call('button.set', { id, prop, value });
        return Object.freeze({
            setEnabled: (v) => set('enabled', v !== false),
            setLabel: (v) => set('label', String(v)),
            setTooltip: (v) => set('tooltip', String(v)),
            setChecked: (v) => set('checked', v === true),
            remove: () => set('remove', true),
        });
    };
    const response = (r) => Object.freeze({
        ...r, ok: r.status >= 200 && r.status < 300, json() { return JSON.parse(r.text); },
    });
    const socket = (url, o = {}) => {
        const listeners = { open: [], message: [], close: [], error: [] };
        const id = call('net.socket', {
            url: String(url),
            protocols: Array.isArray(o.protocols) ? o.protocols.map(String) : [],
            fn: fn((type, data) => { for (const l of listeners[type] || []) l(data); }),
        });
        const s = {
            send: (text) => call('socket.send', { id, text: typeof text === 'string' ? text : J(text) }),
            close: () => call('socket.close', { id }),
            on: (type, cb) => {
                if (listeners[type] && typeof cb === 'function') listeners[type].push(cb);
                return s;
            },
        };
        return Object.freeze(s);
    };
    const channel = (args) => {
        const listeners = { open: [], data: [], close: [], error: [] };
        const id = call('device.open', {
            ...args,
            fn: fn((type, data) => { for (const l of listeners[type] || []) l(data); }),
        });
        const c = {
            id,
            write: (data, characteristic) => call('device.write', {
                id, data: String(data ?? ''), characteristic: characteristic === undefined ? null : String(characteristic),
            }),
            read: (characteristic) => promise('device.read', { id, characteristic: String(characteristic ?? '') }),
            subscribe: (characteristic) => promise('device.subscribe', { id, characteristic: String(characteristic ?? '') }),
            close: () => call('device.close', { id }),
            on: (type, cb) => {
                if (listeners[type] && typeof cb === 'function') listeners[type].push(cb);
                return c;
            },
        };
        return Object.freeze(c);
    };
    const info = call('plugin.info', null);
    g.app = Object.freeze({
        apiLevel: API_LEVEL,
        plugin: Object.freeze(info),
        log: Object.freeze({ info: log('info'), warn: log('warn'), error: log('error') }),
        self: () => call('self', null),
        device: Object.freeze({
            kinds: () => call('device.kinds', null),
            serialPorts: () => promise('device.serialPorts', {}),
            bleScan: (o = {}) => promise('device.bleScan', { service: String(o.service ?? ''), timeout: Number(o.timeout) || 8000 }),
            open: (o = {}) => channel({
                kind: String(o.kind ?? ''),
                id: o.id === undefined || o.id === null ? '' : String(o.id),
                baud: Number(o.baud) || 115200,
                host: String(o.host ?? ''),
                port: Number(o.port) || 0,
                service: String(o.service ?? ''),
            }),
        }),
        ui: Object.freeze({
            button,
            pane,
            menu: (o = {}) => handle('ui.menu.off', call('ui.menu', {
                label: String(o.label ?? ''), icon: String(o.icon ?? ''), fn: fn(o.onSelect),
            })),
            notify: (t) => call('ui.notify', { text: String(t) }),
            openUrl: (u) => call('ui.openUrl', { url: String(u) }),
            playVideo: (u, o = {}) => call('ui.playVideo', { url: String(u), title: String(o.title ?? '') }),
            alert: (title, t) => call('ui.alert', { title: String(title ?? ''), text: String(t ?? '') }),
            confirm: (title, t) => promise('ui.confirm', { title: String(title ?? ''), text: String(t ?? '') }),
            prompt: (title, t, value) => promise('ui.prompt', {
                title: String(title ?? ''), text: String(t ?? ''), value: value === undefined ? '' : String(value),
            }),
        }),
        map: Object.freeze({
            points: (layer, pts) => call('map.points', { layer: String(layer ?? ''), points: pts || [] }),
            lines: (layer, ls, style) => call('map.lines', { layer: String(layer ?? ''), lines: ls || [], style: style || {} }),
            geojson: (layer, data, style) => call('map.geojson', {
                layer: String(layer ?? ''), data: typeof data === 'string' ? JSON.parse(data) : (data || null), style: style || {},
            }),
            tiles: (layer, o) => call('map.tiles', { layer: String(layer ?? ''), ...(o || {}) }),
            clear: (layer) => call('map.clear', { layer: String(layer ?? '') }),
            goTo: (lat, lon, zoom) => call('map.goto', {
                lat: Number(lat), lon: Number(lon), zoom: zoom === undefined ? null : Number(zoom),
            }),
            view: () => call('map.view', null),
            on: (event, cb) => handle('map.off', call('map.on', { event: String(event), fn: fn(cb) })),
            pick: (prompt) => promise('map.pick', { prompt: String(prompt ?? '') }),
            elevation: (pts) => promise('map.elevation', { points: pts || [] }),
            addPoint: (lat, lon, name) => call('map.addpoint', { lat: Number(lat), lon: Number(lon), name: String(name ?? '') }),
            addGeoJSON: (name, gj) => call('map.addgeojson', {
                name: String(name ?? 'layer'), data: typeof gj === 'string' ? JSON.parse(gj) : gj,
            }),
            metric: () => call('map.metric', null),
        }),
        items: Object.freeze({
            list: () => call('items.list', null),
            get: (id) => call('items.get', { id: String(id) }),
            add: (item) => call('items.add', { item: item || {} }),
            update: (id, patch) => call('items.update', { id: String(id), patch: patch || {} }),
            remove: (id) => call('items.remove', { id: String(id) }),
            on: (cb) => handle('items.off', call('items.on', { fn: fn(cb) })),
        }),
        cot: Object.freeze({
            send: (xml) => call('cot.send', { xml: String(xml) }),
            on: (cb) => handle('cot.off', call('cot.on', { fn: fn(cb) })),
            connected: () => call('cot.connected', null),
            marker: (o) => call('cot.marker', o || {}),
            inject: (xml, o = {}) => call('cot.inject', {
                xml: String(xml), via: o.via === undefined ? '' : String(o.via), relay: o.relay !== false,
            }),
            outgoing: (cb) => handle('cot.outgoing.off', call('cot.outgoing', { fn: fn(cb) })),
            link: (o = {}) => call('cot.link', {
                name: String(o.name ?? ''), connected: o.connected === true, detail: String(o.detail ?? ''),
            }),
        }),
        net: Object.freeze({
            fetch: (url, o = {}) => promise('net.fetch', {
                url: String(url),
                method: o.method || 'GET',
                headers: o.headers || {},
                body: o.body === undefined || o.body === null ? null : (typeof o.body === 'string' ? o.body : J(o.body)),
                json: o.body !== undefined && o.body !== null && typeof o.body !== 'string',
                timeout: o.timeout || 30000,
                binary: o.binary === true,
            }).then(response),
            socket,
        }),
        storage: Object.freeze({
            get: (key, fallback) => {
                const t = call('storage.get', { key: String(key) });
                return t === null || t === undefined ? fallback : JSON.parse(t);
            },
            set: (key, v) => call('storage.set', { key: String(key), value: J(v) }),
            remove: (key) => call('storage.remove', { key: String(key) }),
            keys: () => call('storage.keys', null),
        }),
        files: Object.freeze({
            read: (name) => call('files.read', { name: String(name) }),
            write: (name, text) => call('files.write', { name: String(name), text: String(text) }),
            list: () => call('files.list', null),
            open: (o) => promise('files.open', o || {}),
            save: (o) => promise('files.save', o || {}),
        }),
        location: Object.freeze({
            current: () => call('location.current', null),
            watch: (cb) => handle('location.off', call('location.watch', { fn: fn(cb) })),
        }),
        bus: Object.freeze({
            emit: (topic, data) => call('bus.emit', { topic: String(topic), data: data === undefined ? null : data }),
            on: (topic, cb) => handle('bus.off', call('bus.on', { topic: String(topic), fn: fn(cb) })),
            provide: (name, f) => call('bus.provide', { name: String(name), fn: fn(f) }),
            call: (name, ...args) => promise('bus.call', { name: String(name), args }),
            services: () => call('bus.services', null),
        }),
    });
})
