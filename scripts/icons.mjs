#!/usr/bin/env node
// Builds the app's icons.

import { readFileSync, writeFileSync, existsSync, mkdirSync, readdirSync, unlinkSync } from 'node:fs';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';

const HERE = dirname(fileURLToPath(import.meta.url));
const ROOT = resolve(HERE, '..');
const PACKAGE = process.env.SA_ICON_PACKAGE ?? join(ROOT, 'node_modules', '@material-symbols', 'svg-300', 'outlined');
const OUT = join(ROOT, 'src', 'app', 'icons');

// Every glyph the desktop draws.
const ICONS = [
    // the command bar and the frame
    'menu', 'search', 'settings', 'close', 'help', 'schedule', 'wifi', 'wifi_off', 'terminal',
    'chevron_right', 'chevron_left', 'keyboard_arrow_down', 'left_panel_close', 'left_panel_open',
    'bottom_panel_close', 'bottom_panel_open',
    // the navigation rail
    'layers', 'satellite_alt', 'folder', 'cloud_download', 'map',
    // the tool palette
    'pan_tool', 'straighten', 'crop_free', 'explore', 'trending_up', 'visibility', 'visibility_off',
    'info', 'location_on', 'polyline', 'pentagon', 'route',
    // the map's own controls
    'add', 'remove', 'navigation', 'north', 'view_in_ar', 'public', 'my_location', 'filter_center_focus',
    // layer rows
    'grid_on', 'grid_4x4', 'landscape', 'apartment', 'forest', 'sunny', 'opacity', 'palette', 'contrast',
    // the receiver
    'usb', 'bluetooth', 'history', 'sensors',
    // everywhere
    'check', 'warning', 'error', 'delete', 'content_copy', 'download', 'upload', 'edit', 'tune',
    'timeline', 'show_chart', 'target',
    // the ribbon and the contents pane
    'zoom_in', 'zoom_out', 'folder_open', 'link_off', 'toc', 'check_box', 'check_box_outline_blank',
    'arrow_drop_down', 'square_foot', 'area_chart',
    'table', 'table_view', 'arrow_selector_tool', 'deselect', 'ads_click', 'category', 'style', 'label',
    'construction', 'handyman', 'hub', 'join', 'merge', 'call_split', 'content_cut', 'blur_on', 'bookmark',
    'bookmark_add', 'bookmarks', 'image', 'save', 'save_as', 'note_add', 'file_open', 'add_location_alt', 'draw',
    'gesture', 'circle', 'radio_button_unchecked', 'adjust', 'text_fields', 'calculate', 'functions',
    'query_stats', 'swap_vert', 'arrow_upward', 'arrow_downward', 'zoom_out_map', 'photo_camera', 'print',
    'language', 'travel_explore', 'grid_view', 'hexagon', 'scatter_plot', 'bubble_chart', 'account_tree',
    'upload_file', 'select_all', 'undo', 'center_focus_strong', 'waves', 'line_axis', 'filter_alt', 'sort',
    'bar_chart', 'pin_drop', 'flag', 'elevation', 'rectangle', 'crop_square', 'stack', 'layers_clear',
    'leaderboard', 'altitude', 'shape_line', 'conversion_path', 'join_inner', 'rotate_right', 'transform',
    'schema', 'data_table', 'dataset', 'tag', 'format_color_fill', 'border_color', 'line_weight', 'gradient',
    'donut_small', 'heat', 'grain', 'more_horiz', 'change_history', 'content_paste', 'air', 'edit_note', 'lens_blur', 'landslide', 'mountain_flag', 'ssid_chart', 'vital_signs',
    'dark_mode', 'nightlight', 'legend_toggle', 'feedback', 'menu_book', 'partly_cloudy_day', 'image_search', 'download_for_offline', 'storage', 'keyboard', 'star', 'keyboard_arrow_up',
    'account_circle', 'logout', 'groups', 'chat', 'cell_tower', 'person_pin_circle', 'share_location', 'podcasts', 'bolt', 'refresh', 'send', 'qr_code',
    'notifications', 'notifications_active', 'minimize', 'filter_none', 'done_all', 'delete_sweep',
    'mail', 'lock', 'login', 'person_add', 'badge', 'key',
    'add_road', 'road', 'train', 'border_outer', 'park', 'water', 'stream', 'hiking', 'fork_right', 'signpost', 'sailing', 'location_city', 'electric_bolt', 'camping', 'panorama', 'phishing', 'directions_boat', 'local_parking', 'storefront', 'emergency', 'water_drop', 'directions_walk', 'flight', 'sos', 'directions_car', 'pets', 'flood', 'grass', 'fence', 'home_pin',
    'drone', 'flight_takeoff', 'flight_land', 'videocam', 'motion_photos_on', 'pause_circle', 'near_me', 'play_arrow', 'link', 'cycle', 'extension',
    'lasso_select', 'contacts', 'smart_display', 'package_2', 'sync', 'rss_feed', 'description', 'dashboard', 'radio',
    'devices', 'edit_square', 'add_circle', 'crisis_alert', 'radio_button_checked', 'stop_circle', 'replay', 'linear_scale',
    'trip_origin', 'cloud_off', 'cloud_done', 'lock_open', 'point_scan', 'add_location', 'location_searching', 'person_pin',
    'control_camera', 'open_in_full', 'article', 'location_off', 'receipt_long', 'attach_file', 'dns', 'open_in_new',
    'arrow_back', 'person', 'cloud_upload', 'ios_share', 'pie_chart', 'calendar_month',
    'fast_rewind', 'fast_forward', 'pause', 'list', 'brightness_empty', 'moving',
    // the bundled plugins
    'campaign', 'checklist', 'clear_all', 'cyclone', 'earthquake', 'fit_screen', 'home', 'how_to_reg',
    'local_fire_department', 'person_remove', 'person_search', 'playlist_add', 'radar', 'task_alt', 'thermostat',
    'wb_twilight',
];

const check = process.argv.includes('--check');
if (!existsSync(PACKAGE)) {
    console.error(`[icons] no icon package at ${PACKAGE} -- set SA_ICON_PACKAGE to an unpacked @material-symbols/svg-300/outlined`);
    process.exit(1);
}

const missing = ICONS.filter((name) => !existsSync(join(PACKAGE, `${name}.svg`)));
if (missing.length) {
    console.error(`[icons] the package has no ${missing.join(', ')}`);
    process.exit(1);
}

let problems = 0;
if (!check) mkdirSync(OUT, { recursive: true });
for (const name of ICONS) {
    const svg = readFileSync(join(PACKAGE, `${name}.svg`), 'utf8').trim() + '\n';
    const target = join(OUT, `${name}.svg`);
    const now = existsSync(target) ? readFileSync(target, 'utf8') : null;
    if (check) {
        if (now !== svg) {
            console.error(`[icons] ${name}.svg is ${now === null ? 'missing' : 'stale'}`);
            problems++;
        }
    } else if (now !== svg) {
        writeFileSync(target, svg);
    }
}

// An icon dropped from the list goes from the tree too, or it ships unused.
const wanted = new Set(ICONS.map((name) => `${name}.svg`));
for (const file of existsSync(OUT) ? readdirSync(OUT) : []) {
    if (!file.endsWith('.svg') || wanted.has(file)) continue;
    if (check) {
        console.error(`[icons] ${file} is in the tree and not in the list`);
        problems++;
    } else {
        unlinkSync(join(OUT, file));
    }
}

if (problems) process.exit(1);
console.log(`[icons] ${check ? 'ok' : 'wrote'} -- ${ICONS.length} icons from @material-symbols/svg-300 (outlined)`);
