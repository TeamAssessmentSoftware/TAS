export type AppName = string;

export type Permission = 'network' | 'cot' | 'location' | 'files' | 'items' | 'devices';

export interface PluginInfo {
    readonly id: string;
    readonly name: string;
    readonly version: string;
    readonly dir: string;
    readonly dataDir: string;
    readonly apiLevel: number;
    readonly app: AppName;
    readonly appVersion?: string;
    readonly platform: 'windows' | 'linux' | 'macos' | 'web' | 'android' | 'ios';
    readonly permissions: ReadonlyArray<Permission>;
}

export interface Handle {
    off(): void;
}

export interface LatLon {
    lat: number;
    lon: number;
}

export type Point = [number, number] | LatLon;

export interface ToolButtonOptions {
    label: string;
    icon?: string;
    tooltip?: string;
    onClick?: () => void | Promise<void>;
}

export interface ToolButton {
    setEnabled(on: boolean): void;
    setLabel(label: string): void;
    setTooltip(text: string): void;
    setChecked(on: boolean): void;
    remove(): void;
}

export interface MenuOptions {
    label: string;
    icon?: string;
    onSelect: (at: LatLon) => void | Promise<void>;
}

export interface TextOptions {
    label?: string;
    value?: string;
    placeholder?: string;
    lines?: number;
    onChange?: (value: string) => void;
    onSubmit?: (value: string) => void;
}

export interface NumberOptions {
    label?: string;
    value?: number;
    min?: number;
    max?: number;
    step?: number;
    decimals?: number;
    suffix?: string;
    onChange?: (value: number) => void;
}

export interface SelectOptions {
    label?: string;
    value?: string;
    options: Array<string | { value: string; label?: string }>;
    onChange?: (value: string) => void;
}

export interface CheckOptions {
    label: string;
    value?: boolean;
    onChange?: (on: boolean) => void;
}

export interface ButtonOptions {
    label: string;
    icon?: string;
    primary?: boolean;
    onClick?: () => void | Promise<void>;
}

export interface ListItem {
    label: string;
    detail?: string;
    value?: unknown;
}

export interface ListOptions {
    items: Array<string | ListItem>;
    height?: number;
    onSelect?: (value: unknown) => void;
}

export interface ProgressOptions {
    label?: string;
    value?: number;
}

export interface ImageOptions {
    label?: string;
    height?: number;
    placeholder?: string;
}

export interface Pane {
    heading(text: string): Pane;
    hint(text: string): Pane;
    separator(): Pane;
    label(id: string, caption: string, value?: string): Pane;
    text(id: string, options: TextOptions): Pane;
    number(id: string, options: NumberOptions): Pane;
    select(id: string, options: SelectOptions): Pane;
    check(id: string, options: CheckOptions): Pane;
    button(id: string, options: ButtonOptions): Pane;
    list(id: string, options: ListOptions): Pane;
    progress(id: string, options?: ProgressOptions): Pane;
    image(id: string, options?: ImageOptions): Pane;
    set(id: string, value: unknown): Pane;
    get(id: string): unknown;
    enable(id: string, on?: boolean): Pane;
    visible(id: string, on?: boolean): Pane;
    setTitle(title: string): Pane;
    clear(): Pane;
    show(): Pane;
}

export interface MapPoint {
    lat: number;
    lon: number;
    name?: string;
    description?: string;
    colour?: string;
    icon?: string;
    course?: number;
}

export interface MapLine {
    name?: string;
    points: Point[];
}

export interface LineStyle {
    colour?: string;
    width?: number;
}

export interface ShapeStyle {
    colour?: string;
    width?: number;
    fillOpacity?: number;
    radius?: number;
}

export interface TileOptions {
    url: string;
    maxZoom?: number;
    opacity?: number;
    attribution?: string;
}

export interface MapView {
    lat: number;
    lon: number;
    zoom: number;
    bearing: number;
    pitch: number;
    bounds: { north: number; south: number; east: number; west: number };
}

export type ItemKind = 'point' | 'line' | 'area' | 'circle';

export interface MapItem {
    id: string;
    kind: ItemKind;
    type: string;
    name: string;
    notes: string;
    colour: string;
    symbol?: string;
    lat?: number;
    lon?: number;
    radius?: number;
    points?: Array<[number, number]>;
    updatedAt?: number;
}

export interface NewItem {
    kind: ItemKind;
    type?: string;
    name?: string;
    notes?: string;
    colour?: string;
    symbol?: string;
    lat?: number;
    lon?: number;
    radius?: number;
    points?: Array<[number, number]>;
}

export interface ItemChange {
    change: 'add' | 'update' | 'remove';
    id: string;
    item: MapItem | null;
}

export interface CotMessage {
    xml: string;
    via: string;
    kind: 'item' | 'chat' | 'delete' | 'other';
    uid?: string;
    type?: string;
    callsign?: string;
    lat?: number;
    lon?: number;
    hae?: number;
    how?: string;
    remarks?: string;
    stale?: string;
    course?: number;
    from?: string;
    room?: string;
    text?: string;
}

export interface CotMarkerOptions {
    uid?: string;
    callsign?: string;
    name?: string;
    lat: number;
    lon: number;
    type?: string;
    remarks?: string;
    staleSeconds?: number;
}

export interface FetchOptions {
    method?: string;
    headers?: Record<string, string>;
    body?: string | object;
    timeout?: number;
    binary?: boolean;
}

export interface FetchResponse {
    readonly status: number;
    readonly ok: boolean;
    readonly url: string;
    readonly headers: Readonly<Record<string, string>>;
    readonly text: string;
    readonly base64?: string;
    json<T = unknown>(): T;
}

export interface Socket {
    send(data: string | object): boolean;
    close(): void;
    on(event: 'open' | 'close', callback: () => void): Socket;
    on(event: 'message', callback: (text: string) => void): Socket;
    on(event: 'error', callback: (reason: string) => void): Socket;
}

export interface OpenedFile {
    name: string;
    path: string;
    text: string;
}

export interface Position {
    lat: number;
    lon: number;
    altitude?: number;
    accuracy?: number;
    heading?: number;
    speed?: number;
    source: string;
}

export interface BusMeta {
    from: string;
    topic: string;
}

export type DeviceKind = 'serial' | 'tcp' | 'ble';

export interface DeviceInfo {
    id: string;
    name: string;
    detail?: string;
}

export interface DeviceOpenOptions {
    kind: DeviceKind;
    /** A serial port's or Bluetooth device's id, from serialPorts() or bleScan(). */
    id?: string;
    baud?: number;
    host?: string;
    port?: number;
    /** A Bluetooth GATT service UUID. */
    service?: string;
}

export interface DeviceChannel {
    readonly id: number;
    /** Base64 data to write. */
    write(base64: string, characteristic?: string): boolean | Promise<void>;
    /** Reads a Bluetooth characteristic as base64. */
    read(characteristic: string): Promise<string>;
    /** Reports a characteristic's notifications as data events. */
    subscribe(characteristic: string): Promise<void>;
    close(): void;
    on(event: 'open', callback: (info: { name: string }) => void): DeviceChannel;
    on(event: 'data', callback: (data: string | { characteristic: string; data: string }) => void): DeviceChannel;
    on(event: 'close' | 'error', callback: (why: string) => void): DeviceChannel;
}

export interface OwnTraffic {
    kind: 'pli' | 'chat';
    uid: string;
    callsign: string;
    team: string;
    role: string;
    lat?: number;
    lon?: number;
    hae?: number;
    course?: number;
    speed?: number;
    battery?: number;
    text?: string;
    room?: string;
    messageId?: string;
}

export interface Self {
    uid: string;
    callsign: string;
    team: string;
    role: string;
    lat?: number;
    lon?: number;
}

export interface PluginApi {
    readonly apiLevel: number;
    readonly plugin: PluginInfo;
    readonly log: {
        info(...values: unknown[]): void;
        warn(...values: unknown[]): void;
        error(...values: unknown[]): void;
    };
    readonly ui: {
        button(options: ToolButtonOptions): ToolButton;
        pane(options?: { title?: string; icon?: string }): Pane;
        menu(options: MenuOptions): Handle;
        notify(text: string): void;
        openUrl(url: string): boolean;
        playVideo(url: string, options?: { title?: string }): boolean;
        alert(title: string, text: string): void;
        confirm(title: string, text: string): Promise<boolean>;
        prompt(title: string, text: string, value?: string): Promise<string | null>;
    };
    readonly map: {
        points(layer: string, points: MapPoint[]): void;
        lines(layer: string, lines: MapLine[], style?: LineStyle): void;
        geojson(layer: string, data: object | string, style?: ShapeStyle): number;
        tiles(layer: string, options: TileOptions): void;
        clear(layer: string): void;
        goTo(lat: number, lon: number, zoom?: number): void;
        view(): MapView | null;
        on(event: 'click' | 'longpress', callback: (at: LatLon) => void): Handle;
        on(event: 'moveend', callback: (view: MapView) => void): Handle;
        pick(prompt?: string): Promise<LatLon>;
        elevation(points: Point[]): Promise<Array<number | null>>;
        addPoint(lat: number, lon: number, name: string): void;
        addGeoJSON(name: string, geojson: object | string): boolean;
        metric(): boolean;
    };
    readonly items: {
        list(): MapItem[];
        get(id: string): MapItem | null;
        add(item: NewItem): string;
        update(id: string, patch: Partial<NewItem>): boolean;
        remove(id: string): boolean;
        on(callback: (change: ItemChange) => void): Handle;
    };
    readonly cot: {
        send(xml: string): boolean;
        on(callback: (message: CotMessage) => void): Handle;
        connected(): boolean;
        marker(options: CotMarkerOptions): string;
        /** Hands CoT to the program and relays it unless relay is false. */
        inject(xml: string, options?: { via?: string; relay?: boolean }): boolean;
        /** Listens to the position reports and chat the program sends. */
        outgoing(callback: (traffic: OwnTraffic) => void): Handle;
        /** Marks this plugin as a TAK link that carries chat and positions. */
        link(options: { name?: string; connected: boolean; detail?: string }): void;
    };
    /** Needs API level 4 and the devices permission. */
    readonly device: {
        kinds(): DeviceKind[];
        serialPorts(): Promise<DeviceInfo[]>;
        bleScan(options?: { service?: string; timeout?: number }): Promise<DeviceInfo[]>;
        open(options: DeviceOpenOptions): DeviceChannel;
    };
    /** Tells who the user is on the TAK network. */
    self(): Self;
    readonly net: {
        fetch(url: string, options?: FetchOptions): Promise<FetchResponse>;
        socket(url: string, options?: { protocols?: string[] }): Socket;
    };
    readonly storage: {
        get<T = unknown>(key: string, fallback?: T): T;
        set(key: string, value: unknown): void;
        remove(key: string): void;
        keys(): string[];
    };
    readonly files: {
        read(name: string): string | null;
        write(name: string, text: string): boolean;
        list(): string[];
        open(options?: { title?: string; filter?: string }): Promise<OpenedFile | null>;
        save(options: { title?: string; name?: string; filter?: string; text: string }): Promise<boolean>;
    };
    readonly location: {
        current(): Position | null;
        watch(callback: (position: Position) => void): Handle;
    };
    readonly bus: {
        emit(topic: string, data?: unknown): void;
        on(topic: string, callback: (data: unknown, meta: BusMeta) => void): Handle;
        provide(name: string, fn: (...args: any[]) => unknown): boolean;
        call<T = unknown>(name: string, ...args: unknown[]): Promise<T>;
        services(): string[];
    };
}

declare global {
    const app: PluginApi;
}
