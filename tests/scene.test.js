"use strict";

const assert = require("node:assert/strict");
const {plan, asWord, asFloat} = require("../scripts/phoenix-style.js");

const root = new Uint32Array(40);
root.set([0, 0, 900, 600, 0, 0, 900, 600].map(asWord), 2);
root.set([0, 0.1, 0.12, 1].map(asWord), 12);
const palette = {Window: [0.1, 0.2, 0.16, 0.32]};

const opaque = plan(root, 1, 1, palette, true);
assert.equal(opaque.length, 1);
assert.equal(asFloat(opaque[0][1][3]), 1);
assert.equal(opaque[0][1][2], asWord(palette.Window[2]));

const translucent = plan(root, 1, 1, palette);
assert.equal(translucent.length, 1);
assert.equal(translucent[0][1][3], asWord(palette.Window[3]));
