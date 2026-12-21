// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
// node tools/pack-legionary.js <game folder> <extracted PNG root> <new output file>
'use strict';
const fs = require('node:fs');
const path = require('node:path');
const { crc32 } = require('node:zlib');
const rle = require('../sdk/tools/lib/rle');
const png = require('../sdk/tools/lib/png');

const rows = { DEATH: 20, FIGHT: 14, IDLE: 8, TAUNT: 10, TRANSITION: 6, WALK: 15 };
const directions = 8, scale = 4, side = 150, count = 1168;
const [game, root, output] = process.argv.slice(2);
function check(ok, reason) {
	if (!ok) throw new Error(reason);
}

function readSheets() {
	// Prefix-compressed HMMSYS index, as in sdk/tools/extract-data.js.
	const data = fs.readFileSync(path.join(game, 'Packs', 'Units.pak'));
	check(data.toString('latin1', 0, 15) === 'HMMSYS PackFile', 'Unknown Units.pak format');
	const sheets = new Map();
	let prev = '', pos = 0x28;
	for (let i = 0; i < data.readUInt32LE(0x20); i++) {
		const len = data[pos++], shared = data[pos++];
		check(shared <= prev.length && shared <= len, 'Invalid Units.pak index');
		prev = prev.slice(0, shared) + data.toString('latin1', pos, pos + len - shared);
		pos += len - shared;
		const offset = data.readUInt32LE(pos), bytes = data.readUInt32LE(pos + 4);
		pos += 8;
		const match = /^UNITS\\RHASTATUS\\([A-Z_]+)\.RLE\.MMP$/i.exec(prev);
		if (!match) continue;
		const name = match[1].toUpperCase();
		check(!sheets.has(name) && offset + bytes <= data.length, 'Invalid sheet ' + name);
		sheets.set(name, rle.parse(data.subarray(offset, offset + bytes)));
	}
	return sheets;
}

function fingerprint(data) {
	let h = 14695981039346656037n;
	for (const b of data) h = BigInt.asUintN(64, (h ^ BigInt(b)) * 1099511628211n);
	return h;
}

// Each sheet has its own palette. The low 64 slots are reserved for the game's player shades.
function matcher(palette, cache) {
	cache.fill(0);
	for (let i = 64 * 4; i < 256 * 4; i += 4) {
		check(Math.min(palette[i], palette[i + 2]) - palette[i + 1] < 24, 'Unexpected magenta in native material palette');
	}
	return (r, g, b) => {
		const rgb = (r << 16) | (g << 8) | b;
		if (cache[rgb]) return cache[rgb];
		let best = 64, distance = Infinity;
		for (let i = 64; i < 256; i++) {
			const dr = r - palette[4 * i + 2], dg = g - palette[4 * i + 1], db = b - palette[4 * i];
			const d = dr * dr + dg * dg + db * db;
			if (d < distance) {
				distance = d;
				best = i;
				if (!d) break;
			}
		}
		cache[rgb] = best;
		return best;
	};
}

// A subpixel on the soft fringe belongs to the nearest opaque cell. Do not infer the
// player index from magenta: the SDK's export loses three bits of saturation.
function edgeIndex(pixels, w, h, x, y) {
	const cx = x >> 2, cy = y >> 2;
	let nearest = Infinity, result = -1;
	for (let v = Math.max(0, cy - 2); v <= Math.min(h - 1, cy + 2); v++) {
		for (let u = Math.max(0, cx - 2); u <= Math.min(w - 1, cx + 2); u++) {
			const index = pixels[v * w + u];
			if (index < 0) continue;
			const dx = u * scale + 1.5 - x, dy = v * scale + 1.5 - y;
			const d = dx * dx + dy * dy;
			if (d < nearest) {
				nearest = d;
				result = index;
			}
		}
	}
	return result;
}

function encode(cell, file, shadow, match, stats) {
	const raw = fs.readFileSync(file);
	const size = side * scale;
	check(raw.readUInt32BE(16) === size && raw.readUInt32BE(20) === size && raw[25] === 6, 'Expected 600x600 RGBA in ' + file);
	const image = png.decode(raw);
	const native = rle.decodeFrame(cell);
	const width = cell.w * scale, height = cell.h * scale;
	const result = Buffer.alloc(width * height * (shadow ? 1 : 2));
	for (let y = 0; y < height; y++) {
		let p = ((cell.y0 * scale + y) * size + cell.x0 * scale) * 4;
		for (let x = 0; x < width; x++, p += 4) {
			const i = y * width + x;
			const alpha = image.data[p + 3];
			const index = native[(y >> 2) * cell.w + (x >> 2)];
			if ((x & 3) === 1 && (y & 3) === 1) {
				check((index >= 0) === (alpha >= (shadow ? 64 : 128)), 'Native mask mismatch in ' + file);
				stats.maskChecks++;
			}
			if (!alpha) continue;
			if (shadow) {
				result[i] = Math.min(alpha, 128);
				continue;
			}
			const owner = index >= 0 ? index : edgeIndex(native, cell.w, cell.h, x, y);
			if (owner < 0) continue;
			let value = owner;
			if (owner < 64) stats.teamSamples++;
			else {
				const r = image.data[p], g = image.data[p + 1], b = image.data[p + 2];
				// Do not quantize the reconstruction's magenta fringe into a neutral material.
				if (Math.min(r, b) - g <= 16) value = match(r, g, b);
				if (index >= 64 && value !== index) stats.refinedSamples++;
			}
			result[2 * i] = value;
			result[2 * i + 1] = alpha;
		}
	}
	return result;
}

function build() {
	check(game && root && output, 'Usage: node tools/pack-legionary.js <game folder> <extracted PNG root> <new output file>');
	check(typeof crc32 === 'function', 'Node.js with zlib.crc32 is required');
	check(!fs.existsSync(output), 'Output already exists');
	const meta = JSON.parse(fs.readFileSync(path.join(root, 'manifest.json'), 'utf8').replace(/^\uFEFF/, ''));
	check(meta.unit === 'RHastatus' && meta.scale === scale && meta.source_canvas.join() === '150,150' &&
		meta.output_canvas.join() === '600,600' && meta.directions.join() === '0,1,2,3,4,5,6,7', 'Unexpected manifest');
	const sheets = readSheets();
	const header = Buffer.alloc(12 + count * 32);
	header.write('IRHD0001', 'ascii');
	header.writeUInt32LE(count, 8);
	const cache = new Uint8Array(1 << 24);
	const keys = new Set(), payloads = [];
	let offset = header.length;
	const stats = { bodies: 0, shadows: 0, maskChecks: 0, teamSamples: 0, refinedSamples: 0 };
	const fd = fs.openSync(path.join(game, 'rle.mmp'), 'r');
	try {
		for (const [action, frames] of Object.entries(rows)) {
			for (const shadow of [false, true]) {
				const name = action + (shadow ? '_SHADOW' : '');
				const sheet = sheets.get(name);
				check(sheet && sheet.cols === directions && sheet.rows === frames && sheet.mode === (shadow ? 4 : 2) &&
					(shadow || sheet.paletteCount === 256), 'Unexpected native sheet ' + name);
				check(meta.animation_frame_counts[action][shadow ? 'shadow' : 'unit'] === sheet.cells.length, 'Unexpected count ' + name);
				rle.resolveMmp(sheet, fd);
				const match = shadow ? null : matcher(sheet.palette, cache);
				for (const [i, cell] of sheet.cells.entries()) {
					const file = action + '_d' + i % directions + '_f' + String(Math.floor(i / directions)).padStart(2, '0') +
						(shadow ? '_sombra' : '') + '.png';
					check(!cell.empty && cell.fmt === (shadow ? 7 : 1) && cell.x0 >= 0 && cell.y0 >= 0 &&
						cell.x0 + cell.w <= side && cell.y0 + cell.h <= side && cell.x0 + cell.w === cell.x1 + 1 &&
						cell.y0 + cell.h === cell.y1 + 1, 'Unexpected native rectangle ' + file);
					const key = fingerprint(cell.data);
					check(!keys.has(key), 'Duplicate frame ' + file);
					keys.add(key);
					const payload = encode(cell, path.join(root, 'RHastatus', action, file), shadow, match, stats);
					const at = 12 + payloads.length * 32;
					header.writeBigUInt64LE(key, at);
					header.writeUInt32LE(cell.data.length, at + 8);
					header.writeUInt32LE(cell.w, at + 12);
					header.writeUInt32LE(cell.h, at + 16);
					header.writeUInt32LE(cell.fmt, at + 20);
					header.writeUInt32LE(offset, at + 24);
					header.writeUInt32LE(crc32(payload), at + 28);
					offset += payload.length;
					payloads.push(payload);
					if (shadow) stats.shadows++;
					else stats.bodies++;
				}
			}
		}
	} finally {
		fs.closeSync(fd);
	}
	check(payloads.length === count && stats.teamSamples && stats.refinedSamples, 'Incomplete coverage');
	fs.writeFileSync(output, Buffer.concat([header, ...payloads], offset), { flag: 'wx' });
	console.log(JSON.stringify({ records: count, bytes: offset, ...stats }));
}

build();
