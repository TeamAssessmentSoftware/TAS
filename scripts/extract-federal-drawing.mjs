#!/usr/bin/env node
import { existsSync, mkdirSync, readFileSync, writeFileSync } from 'node:fs';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';

const HERE = dirname(fileURLToPath(import.meta.url));
const ROOT = resolve(HERE, '..');
const SIBLINGS = resolve(ROOT, '..');
const firstPresent = (...names) => names.map((n) => resolve(SIBLINGS, n)).find((p) => existsSync(p)) ?? resolve(SIBLINGS, names[0]);
const WEBAPP = firstPresent('app');
const OUT = join(ROOT, 'data', 'federal-drawing.json');
const check = process.argv.includes('--check');

if (!existsSync(WEBAPP)) {
    console.error(`[federal] cannot find the web app at ${WEBAPP}`);
    process.exit(1);
}

const src = readFileSync(join(WEBAPP, 'src', 'app.js'), 'utf8');
const helpers = src.slice(src.indexOf('const _esriRgba'), src.indexOf('function _federalDrawing'));
if (!helpers.includes('_esriArea')) {
    console.error('[federal] app.js has no _esri* symbol helpers — the federal overlays changed shape');
    process.exit(1);
}
const builder = src.slice(src.indexOf('function _federalDrawing'),
                          src.indexOf('\n}', src.indexOf('function _federalDrawing')) + 2);
const api = new Function(`${helpers}\n${builder}\nreturn { _federalDrawing, _esriLine, _esriArea, _esriDot, _esriText };`)();

function drawingExpression(body) {
    const at = body.indexOf('drawing: ');
    if (at < 0) return null;
    let depth = 0;
    for (let i = body.indexOf('(', at); i < body.length; i++) {
        if (body[i] === '(') depth++;
        else if (body[i] === ')') {
            depth--;
            if (depth === 0) return body.slice(at + 'drawing: '.length, i + 1);
        }
    }
    return null;
}

const out = {};
for (const match of src.matchAll(/overlays\.(\w+)\s*=\s*arcgisExportLayer\('([^']+)',\s*\{/g)) {
    const [, id, service] = match;
    const next = src.indexOf('\n    overlays.', match.index + 1);
    const body = src.slice(match.index, next > 0 ? next : match.index + 900);
    const expr = drawingExpression(body);
    if (!expr) continue;
    const dyn = new Function('_federalDrawing', '_esriLine', '_esriArea', '_esriDot', '_esriText', `return ${expr};`)(
        api._federalDrawing, api._esriLine, api._esriArea, api._esriDot, api._esriText);
    out[id] = { service, dynamicLayers: dyn };
}

const DESKTOP_ONLY = ['tnmForests', 'tnmRefuges', 'usfsOwnership', 'tnmEmergency'];
const previous = existsSync(OUT) ? JSON.parse(readFileSync(OUT, 'utf8')) : {};
for (const id of DESKTOP_ONLY) {
    if (!out[id] && previous[id]) out[id] = previous[id];
}

const ids = Object.keys(out);
if (ids.length < 8) {
    console.error(`[federal] only ${ids.length} overlays found; the extractor is reading the wrong shape`);
    process.exit(1);
}

const text = `${JSON.stringify(out, null, 2)}\n`;
if (check) {
    const current = existsSync(OUT) ? readFileSync(OUT, 'utf8') : '';
    if (current !== text) {
        console.error('[federal] data/federal-drawing.json is stale — run this script without --check');
        process.exit(1);
    }
    console.log(`[federal] ok — ${ids.length} overlays match the web app`);
} else {
    mkdirSync(dirname(OUT), { recursive: true });
    writeFileSync(OUT, text);
    console.log(`[federal] wrote ${ids.length} overlays -> ${OUT}`);
}
