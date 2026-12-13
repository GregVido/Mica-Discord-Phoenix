"use strict";

// Phoenix 2.0.101321 x64. These are GPUI scene buffers in the local test target.
const memory = new ArrayBuffer(4);
const float = new Float32Array(memory);
const word = new Uint32Array(memory);
let profilePath;
let profile;
let nextRead = 0;
let restoreCommands = [];
let ready = false;
let reportedError = false;

function initializeScript() {
    return [new host.apiVersionSupport(1, 3)];
}

function configure(path) {
    profilePath = path;
    return 0;
}

function asFloat(value) {
    word[0] = value;
    return float[0];
}

function asWord(value) {
    float[0] = value;
    return word[0];
}

function readProfile() {
    const now = Date.now();
    if (now >= nextRead) {
        nextRead = now + 350;
        const files = host.namespace.Debugger.Utility.FileSystem;
        const file = files.OpenFile(profilePath);
        try {
            profile = JSON.parse(files.CreateTextReader(file, "Utf8").ReadLine());
        } finally {
            file.Close();
        }
    }
    return profile;
}

function boundsAt(values, start) {
    return Array.from({length: 4}, (_, i) => asFloat(values[start + i]));
}

function isDark(values, offset) {
    const lightness = asFloat(values[offset + 14]);
    const saturation = asFloat(values[offset + 13]);
    return values[offset + 10] === 0 && asFloat(values[offset + 15]) > 0.02 &&
        saturation >= 0 && saturation <= 0.28 && lightness >= 0 && lightness < 0.23;
}

function isRoot(values, offset, width, height) {
    const [x, y, w, h] = boundsAt(values, offset + 2);
    const [, , clipWidth, clipHeight] = boundsAt(values, offset + 6);
    return Math.abs(x) < 1 && Math.abs(y) < 1 && Math.abs(w - width) < 1 &&
        Math.abs(h - height) < 1 && Math.abs(clipWidth - w) < 1 &&
        Math.abs(clipHeight - h) < 1 && asFloat(values[offset + 15]) === 1;
}

function classify(rect, frame, scale) {
    const [x, y, w, h] = rect;
    const {width, height, rail, nav, title} = frame;
    const right = x + w;
    const tall = h > height * 0.40;
    if (w <= 8 * scale || h <= 5 * scale) return;
    if (y < title && right > width * 0.85 && w > width * 0.65 && h <= title * 1.15)
        return "Title";
    if (y + h >= height - 18 * scale && !tall) {
        if (x >= nav - 4 * scale && w >= 160 * scale && h >= 28 * scale) return "Composer";
        if (x < rail && w >= 150 * scale && h >= 35 * scale) return "Account";
    }
    if (tall) {
        if (right <= rail + 3 * scale) return "Servers";
        if (x < rail + 4 * scale && right <= nav + 3 * scale) return "Channels";
        if (x > nav + 8 * scale && right >= width - 4 * scale && w <= 360 * scale)
            return "Members";
        if (x >= nav - 5 * scale) return "Chat";
    }
    if (x >= nav - 5 * scale && w > 145 * scale && y <= title + 58 * scale && h <= 58 * scale)
        return "Title";
    if (w >= 32 * scale && h >= 20 * scale) return "Controls";
}

function plan(values, count, scale, palette, opaque = false) {
    const [, , width, height] = boundsAt(values, 2);
    if (width < 320 * scale || height < 210 * scale ||
        !isDark(values, 0) || !isRoot(values, 0, width, height)) return [];

    const frame = {width, height, rail: 72 * scale, nav: 292 * scale, title: 32 * scale};
    for (let i = 1; i < count; ++i) {
        const [x, y, w, h] = boundsAt(values, i * 40 + 2);
        if (isDark(values, i * 40) && x >= 40 * scale && x <= 112 * scale && y <= 55 * scale &&
            w >= 135 * scale && w <= 440 * scale && h >= height * 0.57) {
            frame.rail = x;
            frame.nav = x + w;
            frame.title = Math.max(26 * scale, Math.min(42 * scale, y));
            break;
        }
    }

    const split = count >= 3 && [40, 80].every(offset => isRoot(values, offset, width, height) &&
        isDark(values, offset) && values[offset] === values[0]);
    let roots = 0;
    const edits = [];
    for (let i = 0; i < count; ++i) {
        const offset = i * 40;
        if (!isDark(values, offset)) continue;
        let area;
        let box;
        let duplicate = false;
        if (isRoot(values, offset, width, height)) {
            if (split && i === 1) {
                area = "Title";
                box = [0, 0, width, frame.title];
            } else if (split && i === 2) {
                area = "Servers";
                box = [0, frame.title, frame.rail, height - frame.title];
            } else {
                area = "Window";
                duplicate = roots++ > 0;
            }
        } else {
            area = classify(boundsAt(values, offset + 2), frame, scale);
        }
        if (!area) continue;
        if (box) edits.push([offset + 2, box.concat(box).map(asWord)]);
        const rgb = palette[area].slice(0, 3);
        const alpha = duplicate ? 0 : opaque && area === "Window" ? 1 : palette[area][3];
        edits.push([offset + 12, rgb.concat(alpha).map(asWord)]);
    }
    return edits;
}

function editCommand(address, words) {
    return "ed 0x" + address.toString(16) + " " +
        Array.from(words, value => value.toString(16)).join(" ");
}

function runCommands(commands) {
    const control = host.namespace.Debugger.Utility.Control;
    for (let i = 0; i < commands.length; i += 12)
        for (const _ of control.ExecuteCommand(commands.slice(i, i + 12).join("; "))) { }
}

function restoreTheme() {
    if (restoreCommands.length) {
        const commands = restoreCommands;
        restoreCommands = [];
        runCommands(commands);
    }
    return 0;
}

function applyTheme(scene) {
    try {
        const config = readProfile();
        const [address, length] = host.memory.readMemoryValues(scene.add(0x6C8), 2, 8);
        const count = length.asNumber();
        if (!config || count <= 0 || count > 0x1000) return 0;
        const values = host.memory.readMemoryValues(address, count * 40, 4);
        const edits = plan(values, count, config.scale, config.palette, config.opaque);
        const forward = [];
        restoreCommands = [];
        for (const [offset, data] of edits) {
            const writeAt = address.add(offset * 4);
            forward.push(editCommand(writeAt, data));
            restoreCommands.push(editCommand(writeAt, values.slice(offset, offset + data.length)));
        }
        runCommands(forward);
        if (!ready && edits.length) {
            host.diagnostics.debugLog("PALETTE READY ", edits.length, " edits\n");
            ready = true;
        }
    } catch (error) {
        restoreTheme();
        if (!reportedError) {
            host.diagnostics.debugLog("PALETTE ERROR ", String(error), "\n");
            reportedError = true;
        }
    }
    return 0;
}

if (typeof module !== "undefined") module.exports = {classify, plan, asWord, asFloat};
