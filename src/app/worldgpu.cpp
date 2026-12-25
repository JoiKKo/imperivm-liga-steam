// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#define NOMINMAX
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>

#include <algorithm>
#include <bitset>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "app/worldgpu.h"

#include "app/worldlabels.h"
#include "core/log.h"
#include "game/worldcam.h"
#include "game/worldcontour.h"
#include "game/worldfog.h"
#include "game/worldobjects.h"
#include "game/worldsprites.h"
#include "game/worldterrain.h"
#include "game/worldwater.h"
#include "game/worldwildlife.h"
#include "game/worldzoom.h"

namespace {
// Far land or a label from `src` of its texture to `dst` on screen (NDC), with the brightness info.w.
// Water holds the shallow and deep frames and whether they move. Map gives the projected origin and size of the land.
const char kQuadHlsl[] = R"(
Texture2D tex : register(t0);
Texture2D<float2> shown : register(t1);
Texture2DArray shallow : register(t2);
Texture2DArray deep : register(t3);
SamplerState smp : register(s0);
SamplerState tiled : register(s1);
cbuffer Quad : register(b0) { float4 dst; float4 src; float4 info; float4 water; float4 map; float4 flow; };
struct VSOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
VSOut VS(uint id : SV_VertexID) {
	float2 k = float2(id & 1, id >> 1);
	VSOut o;
	o.pos = float4(lerp(dst.x, dst.z, k.x), lerp(dst.y, dst.w, k.y), 0, 1);
	o.uv = lerp(src.xy, src.zw, k);
	return o;
}
// What the water adds at the projected point p: as much of each (game/worldwater.h) as shows there of what its frame differs from its first.
float3 Moved(float2 p, float2 shows) {
	float3 size;
	shallow.GetDimensions(size.x, size.y, size.z);
	float2 at = p / size.xy;
	float3 by = (shallow.Sample(tiled, float3(at, water.x)).rgb - shallow.Sample(tiled, float3(at, 0)).rgb) * shows.x;
	deep.GetDimensions(size.x, size.y, size.z);
	at = p / size.xy;
	return by + (deep.Sample(tiled, float3(at, water.y)).rgb - deep.Sample(tiled, float3(at, 0)).rgb) * shows.y;
}
float4 PS(VSOut i) : SV_Target {
	float4 land = tex.SampleBias(smp, i.uv, -0.5);
	[branch] if (water.z > 0) {
		float2 p = i.uv * map.zw;
		float3 by = Moved(p + map.xy, shown.Sample(smp, p * flow.xy));
		land.rgb = saturate(land.rgb + by * land.a);
	}
	return float4(saturate(land.rgb * info.w), land.a);
}
)";

// The land's strips at 1:1 (WorldLandStrip), from their array. cam: back-buffer pixels a projected pixel and the back-buffer point of the
// projected origin; ndc: back-buffer pixels to NDC; look.x the brightness, look.y 1 to put the corners on whole back-buffer pixels.
// water: as for the land.
const char kStripHlsl[] = R"(
cbuffer Sprites : register(b0) { float4 cam; float4 ndc; float4 look; float4 water; };
Texture2DArray strips : register(t0);
Texture2DArray<float2> shown : register(t1);
Texture2DArray shallow : register(t2);
Texture2DArray deep : register(t3);
SamplerState smp : register(s0);
SamplerState tiled : register(s1);
SamplerState soft : register(s2);
struct VIn { float4 rect : RECT; float slot : SLOT; uint vid : SV_VertexID; };
struct VOut { float4 pos : SV_Position; float3 uv : TEXCOORD0; float2 p : TEXCOORD1; };
VOut VS(VIn i) {
	float2 k = float2(i.vid & 1, i.vid >> 1);
	float2 b = (i.rect.xy + k * i.rect.zw) * cam.xw + cam.yz;
	if (look.y > 0) b = floor(b + 0.5);
	VOut o;
	o.pos = float4(b * ndc.xy + ndc.zw, 0, 1);
	o.uv = float3(k, i.slot);
	o.p = i.rect.xy + k * i.rect.zw;
	return o;
}
// What the water adds at the projected point p: as much of each (game/worldwater.h) as shows there of what its frame differs from its first.
float3 Moved(float2 p, float2 shows) {
	float3 size;
	shallow.GetDimensions(size.x, size.y, size.z);
	float2 at = p / size.xy;
	float3 by = (shallow.Sample(tiled, float3(at, water.x)).rgb - shallow.Sample(tiled, float3(at, 0)).rgb) * shows.x;
	deep.GetDimensions(size.x, size.y, size.z);
	at = p / size.xy;
	return by + (deep.Sample(tiled, float3(at, water.y)).rgb - deep.Sample(tiled, float3(at, 0)).rgb) * shows.y;
}
float4 PS(VOut i) : SV_Target {
	float4 c = strips.Sample(smp, i.uv);
	[branch] if (water.z > 0) {
		float3 by = Moved(i.p, shown.Sample(soft, i.uv));
		c.rgb = saturate(c.rgb + by * c.a);
	}
	return float4(c.rgb * look.x, c.a);
}
)";

// The foam of the shores (WorldFoam), over the land and its water. foam: the first mask of its frame, and the frame of its picture.
const char kFoamHlsl[] = R"(
cbuffer Sprites : register(b0) { float4 cam; float4 ndc; float4 look; float4 foam; };
Texture2DArray<float> masks : register(t0);
Texture2DArray picture : register(t1);
SamplerState smp : register(s0);
SamplerState tiled : register(s1);
struct VIn { float2 at : AT; uint4 of : OF; uint vid : SV_VertexID; };
struct VOut { float4 pos : SV_Position; float2 in64 : TEXCOORD0; float2 p : TEXCOORD1; nointerpolation uint4 of : TEXCOORD2; };
VOut VS(VIn i) {
	float2 k = float2(i.vid & 1, i.vid >> 1), size = float2(64, i.of.w);
	float2 p = i.at + k * size;
	float2 b = p * cam.xw + cam.yz;
	if (look.y > 0) b = floor(b + 0.5);
	VOut o;
	o.pos = float4(b * ndc.xy + ndc.zw, 0, 1);
	o.in64 = k * size / float2(64, 46);
	o.p = p;
	o.of = i.of;
	return o;
}
float4 PS(VOut i) : SV_Target {
	float3 size;
	picture.GetDimensions(size.x, size.y, size.z);
	float a = masks.Sample(smp, float3(i.in64, foam.x + i.of.x));
	float under = masks.Sample(smp, float3(i.in64, i.of.y == 255 ? 0 : i.of.y));
	if (i.of.y != 255) a *= 1 - under;
	float3 c = saturate(picture.Sample(tiled, float3(i.p / size.xy, foam.y)).rgb * (i.of.z / 100.0));
	return float4(c * look.x, 1) * a;
}
)";

// The instances of game/worldobjects.h (WorldSprite), in the order given, premultiplied. A picture's texels are read as the game keeps them
// (game/worldsprites.h) and coloured here. From a back-buffer pixel a projected pixel on (look.y 1) each shows one texel, as the game's own
// blitters; below, each pixel is the mean of what it covers (the quad grows half a pixel each way so its rim is covered in part too), up to
// six taps a side: nothing is dropped, so nothing flickers as the camera moves. With army.x 1 the mask keeps the sprite's coverage
// and its owner's colour. army.y fades in wildlife, army.z enables tracking and army.w sizes the prints in screen pixels.
const char kSpriteHlsl[] = R"(
cbuffer Sprites : register(b0) { float4 cam; float4 ndc; float4 look; float4 army; };
Texture2D<float4> palettes : register(t0);
Texture2DArray<uint> atlas0 : register(t1);
Texture2DArray<uint> atlas1 : register(t2);
Texture2DArray<uint> atlas2 : register(t3);
Texture2DArray<uint> atlas3 : register(t4);
Texture2DArray<uint> atlas4 : register(t5);
Texture2DArray<uint> atlas5 : register(t6);
struct VIn {
	float4 rect : RECT; uint4 cell : CELL; uint4 look : LOOK; float4 color : COLOR; float alpha : ALPHA; int2 back : BACK; uint vid : SV_VertexID;
};
struct VOut {
	float4 pos : SV_Position; float2 at : TEXCOORD0; nointerpolation float2 size : TEXCOORD1; nointerpolation uint4 cell : TEXCOORD2;
	nointerpolation uint4 look : TEXCOORD3; nointerpolation float4 color : COLOR0; nointerpolation float alpha : TEXCOORD4;
	nointerpolation float scale : TEXCOORD5;
};
VOut VS(VIn i) {
	float2 k = float2(i.vid & 1, i.vid >> 1);
	float2 grow = look.y > 0 || i.look.x >= 6 ? 0 : 0.5 / cam.xw;
	float2 moved = i.back * look.z;
	float2 corner = i.rect.xy + (look.y > 0 ? floor(moved + 0.5) : moved);
	float extra = (i.look.w >> 1) * 0.01 * army.y;
	corner += (round(i.color.rg * 255) - 128) * extra;
	float2 p = corner + k * i.rect.zw * (1 + extra) + (k * 2 - 1) * grow;
	VOut o;
	o.scale = 1 + extra;
	o.at = (p - corner) / o.scale;
	o.size = i.rect.zw;
	o.cell = i.cell;
	o.look = i.look;
	o.color = i.color;
	o.alpha = i.alpha;
	float2 b = p * cam.xw + cam.yz;
	if (i.look.x == 9) {
		o.at = k * i.rect.zw;
		b = corner * cam.xw + cam.yz + (float2(2, 3) + o.at) * army.w;
	}
	if (look.y > 0) b = floor(b + 0.5);
	// A bar too small to be told apart is left out.
	bool hide = ((i.look.x == 6 || i.look.x == 8) && i.rect.w * cam.w < 0.75) || (i.look.x == 9 && army.z == 0);
	o.pos = hide ? float4(0, 0, 0, 1) : float4(b * ndc.xy + ndc.zw, 0, 1);
	return o;
}
uint Byte(uint2 at, uint page) {
	int4 p = int4(at, page & 31, 0);
	uint a = page >> 5;
	uint v = 0;
	[branch] if (a == 0) v = atlas0.Load(p);
	else [branch] if (a == 1) v = atlas1.Load(p);
	else [branch] if (a == 2) v = atlas2.Load(p);
	else [branch] if (a == 3) v = atlas3.Load(p);
	else [branch] if (a == 4) v = atlas4.Load(p);
	else v = atlas5.Load(p);
	return v;
}
float4 Texel(int2 t, VOut i) {
	if (any(t < 0) || any(t >= (int2)i.size)) return 0;
	uint2 at = i.cell.xy + (uint2)t;
	uint page = i.cell.z;
	if (i.look.y == 1) {
		uint bits = Byte(uint2(i.cell.x + ((uint)t.x >> 3), at.y), page);
		return ((bits >> ((uint)t.x & 7)) & 1) ? float4(0, 0, 0, 0.5) : float4(0, 0, 0, 0);
	}
	if (i.look.y == 2) {
		uint x = i.cell.x + 2 * (uint)t.x;
		uint v = Byte(uint2(x, at.y), page) | (Byte(uint2(x + 1, at.y), page) << 8);
		if ((v & 0x8000) == 0) return 0;
		float3 c = float3((v >> 10) & 31, (v >> 5) & 31, v & 31) / 31.0;
		if (i.look.x == 3) return float4(c, 1);
		float lum = dot(c, 1.0 / 3.0);
		return i.look.x == 4 ? float4(c, lum) : float4(0, 0, 0, 1 - lum);
	}
	uint v = Byte(at, page);
	if (v == i.look.z) return 0;
	if (i.look.x == 1) return float4(0, 0, 0, 0.5);
	if (i.look.x == 2) return float4(i.color.rgb, 1) * (v / 255.0);
	return float4(palettes.Load(int3(v, i.cell.w, 0)).rgb, 1);
}
// Choose the array and the sprite format once for the whole footprint. The edge still
// contributes transparent samples to the same divisor, in the same order as Texel.
float4 IndexedBox(Texture2DArray<uint> sheet, VOut i, float2 from, float2 step, int2 n) {
	float4 sum = 0;
	[loop] for (int y = 0; y < n.y; y++) {
		int ty = (int)floor(from.y + y * step.y);
		if ((uint)ty >= (uint)i.size.y) continue;
		[loop] for (int x = 0; x < n.x; x++) {
			int tx = (int)floor(from.x + x * step.x);
			uint v = sheet.Load(int4(i.cell.xy + uint2(tx, ty), i.cell.z & 31, 0));
			float3 rgb = palettes.Load(int3(v, i.cell.w, 0)).rgb;
			sum += ((uint)tx < (uint)i.size.x && v != i.look.z) ? float4(rgb, 1) : 0;
		}
	}
	return sum;
}
float4 MaskBox(Texture2DArray<uint> sheet, VOut i, float2 from, float2 step, int2 n) {
	uint hits = 0;
	[loop] for (int y = 0; y < n.y; y++) {
		int ty = (int)floor(from.y + y * step.y);
		if ((uint)ty >= (uint)i.size.y) continue;
		[loop] for (int x = 0; x < n.x; x++) {
			int tx = (int)floor(from.x + x * step.x);
			uint bits = sheet.Load(int4(i.cell.xy + uint2((uint)tx >> 3, ty), i.cell.z & 31, 0));
			hits += (uint)tx < (uint)i.size.x ? (bits >> ((uint)tx & 7)) & 1 : 0;
		}
	}
	return float4(0, 0, 0, hits * 0.5);
}
float4 FilterBox(VOut i, float2 from, float2 step, int2 n) {
	uint a = i.cell.z >> 5;
	float4 sum = 0;
	[branch] if (i.look.x == 0 && i.look.y == 0 && a < 3) {
		[branch] if (a == 0) sum = IndexedBox(atlas0, i, from, step, n);
		else [branch] if (a == 1) sum = IndexedBox(atlas1, i, from, step, n);
		else sum = IndexedBox(atlas2, i, from, step, n);
	}
	else [branch] if (i.look.y == 1 && a < 3) {
		[branch] if (a == 0) sum = MaskBox(atlas0, i, from, step, n);
		else [branch] if (a == 1) sum = MaskBox(atlas1, i, from, step, n);
		else sum = MaskBox(atlas2, i, from, step, n);
	}
	else {
		[loop] for (int y = 0; y < n.y; y++) {
			[loop] for (int x = 0; x < n.x; x++) sum += Texel((int2)floor(from + float2(x, y) * step), i);
		}
	}
	return sum;
}
// The HD plane starts just after the native row. Resolve player shades before filtering premultiplied samples.
float4 HdPixel(int2 t, VOut i) {
	if (any(t < 0) || any(t >= (int2)i.size * 4)) return 0;
	uint2 at = i.cell.xy + (uint2)t;
	if (i.look.y == 1) {
		at.x += ((uint)i.size.x + 7) >> 3;
		return float4(0, 0, 0, Byte(at, i.cell.z) / 255.0);
	}
	at.x += (uint)i.size.x + (uint)t.x;
	uint index = Byte(at, i.cell.z);
	float a = Byte(at + uint2(1, 0), i.cell.z) / 255.0;
	return float4(palettes.Load(int3(index, i.cell.w, 0)).rgb * a, a);
}
float4 HdSprite(VOut i) {
	float2 at = i.at * 4 - 0.5;
	int2 p = (int2)floor(at);
	float2 f = frac(at);
	float4 top = lerp(HdPixel(p, i), HdPixel(p + int2(1, 0), i), f.x);
	float4 bottom = lerp(HdPixel(p + int2(0, 1), i), HdPixel(p + int2(1, 1), i), f.x);
	return lerp(top, bottom, f.y);
}
float4 Shape(VOut i) {
	if (i.look.x == 7) {
		float2 r = max(i.size * 0.5, 1);
		float2 l = i.at / r - 1;
		float d = length(l);
		float f = max(fwidth(d), 1e-4);
		float ring = max(1 / r.x, 1 / max(r.x * cam.x, 1));
		float a = saturate((d - (1 - ring)) / f + 0.5) * saturate((1 - d) / f + 0.5);
		return float4(i.color.rgb * a, a);
	}
	if (i.look.x == 8) {
		uint x = (uint)max(i.at.x, 0) % 3;
		bool top = i.at.y < 1;
		float3 pale = float3(18, 30, 31) / 31.0, mid = float3(2, 26, 28) / 31.0, dark = float3(0, 3, 23) / 31.0;
		return float4(x == 2 ? float3(0, 0, 0) : top ? (x == 0 ? mid : dark) : (x == 0 ? pale : mid), 1);
	}
	return float4(i.color.rgb, 1) * i.color.a;
}
// Two staggered prints in the soil. Split hooves for deer, a pad and toes for predators.
float PrintDistance(float2 p, bool hoof) {
	p.x = abs(p.x);
	if (hoof) return length(float2((p.x - 1.15) * 1.75, p.y)) - 1.65;
	float pad = length(float2(p.x * 0.78, p.y - 0.95)) - 1.22;
	float toes = min(length(p - float2(0.9, -1.6)), length(p - float2(2.35, -0.5))) - 0.78;
	return min(pad, toes);
}
float4 Prints(VOut i) {
	float2 p = i.at.x < 7 ? i.at - float2(3.5, 6.5) : i.at - float2(10.5, 3.5);
	float d = PrintDistance(p, i.look.z != 0);
	float ink = saturate(0.5 - d * army.w);
	float edge = saturate(0.5 - (d - 0.75) * army.w);
	return float4(lerp(float3(0.10, 0.065, 0.03), float3(1, 0.83, 0.52), ink), 1) * (edge * 0.90);
}
float4 PS(VOut i) : SV_Target {
	[branch] if (i.look.x == 9) return Prints(i) * i.alpha * float4(look.xxx, 1);
	float4 shape = Shape(i);
	float4 c = 0;
	[branch] if (i.look.x >= 6) {
		c = shape;
	}
	else [branch] if (look.w > 0 && (i.look.w & 1) != 0 && i.look.x == i.look.y && i.look.x <= 1) {
		c = HdSprite(i);
	}
	else [branch] if (look.y > 0) {
		c = Texel((int2)floor(i.at), i);
	}
	else {
		float2 span = 1 / (cam.xw * i.scale);
		int2 n = (int2)clamp(ceil(span), 1, 6);
		float2 step = span / n;
		float2 from = i.at - span * 0.5 + step * 0.5;
		c = FilterBox(i, from, step, n);
		c /= n.x * n.y;
	}
	[branch] if (i.look.w > 1) {
		if (i.look.x == 1) c.a = saturate(c.a * (1 + 0.18 * army.y));
		else {
			// Light the upper coat and retain the dark legs. Keep the filtered edge premultiplied.
			float top = 1 - smoothstep(0.12, 0.90, i.at.y / i.size.y);
			float lift = army.y * (0.105 * top - 0.025) + army.z * (0.10 + 0.09 * top);
			c.rgb = clamp(c.rgb * (1 + 0.19 * army.y + 0.12 * army.z) + lift * c.a, 0, c.a);
		}
	}
	c *= i.alpha;
	if (army.x > 0) return float4(i.color.rgb, 1) * c.a;
	c.rgb *= look.x;
	return c;
}
)";

// The two masks use the game's grid filter before bilinear sampling. Never extend the last cell past the sampled ground.
const char kFogHlsl[] = R"(
cbuffer Fog : register(b0) { float4 cam; float4 grid; float4 mode; };
Texture2D<float> explored : register(t0);
Texture2D<float> seen : register(t1);
SamplerState smp : register(s0);
float4 VS(uint id : SV_VertexID) : SV_Position { return float4(float2(id & 1, id >> 1) * float2(2, -2) + float2(-1, 1), 0, 1); }
float4 PS(float4 pos : SV_Position) : SV_Target {
	float2 uv = ((pos.xy - cam.yz) / cam.xw - grid.xy) * grid.zw;
	if (any(uv < 0) || any(uv >= 1)) return float4(0, 0, 0, 1);
	if (mode.x == 0) return float4(seen.SampleLevel(smp, uv, 0).xxx, 1);
	float e = smoothstep(0, 1, explored.SampleLevel(smp, uv, 0));
	float s = smoothstep(0, 1, seen.SampleLevel(smp, uv, 0));
	float f = e * lerp(141.0 / 256.0, 1, s);
	return float4(f, f, f, 1);
}
)";

// Pick one width per settlement. Only its own colour contributes, including at the antialiased edge.
const char kMarkerHlsl[] = R"(
cbuffer Owned : register(b0) { float4 cam; float4 grid; float4 opts; float4 more; float4 rect; float4 owner; };
Texture2D<float> explored : register(t0);
Texture2D<float2> contour : register(t1);
SamplerState smp : register(s0);
struct VOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
VOut VS(uint id : SV_VertexID) {
	VOut o;
	o.uv = float2(id & 1, id >> 1);
	float2 at = lerp(rect.xy, rect.zw, o.uv);
	o.pos = float4(at * more.xy * float2(2, -2) + float2(-1, 1), 0, 1);
	return o;
}
float4 PS(VOut i) : SV_Target {
	float2 mask = contour.SampleLevel(smp, i.uv, 0);
	float coverage = owner.a > 0 ? mask.y : mask.x;
	if (coverage <= 0) return 0;
	float seen = 1;
	if (opts.w > 0) {
		float2 anchor = ((rect.xy + rect.zw) * 0.5 - cam.yz) / cam.xw;
		float2 worldPos = (i.pos.xy - cam.yz) / cam.xw;
		float4 uv = (float4(worldPos, anchor) - grid.xyxy) * grid.zwzw;
		if (any(uv < 0) || any(uv >= 1)) return 0;
		float fog = min(explored.SampleLevel(smp, uv.xy, 0), explored.SampleLevel(smp, uv.zw, 0));
		seen = smoothstep(0, 1, fog);
	}
	return float4(owner.rgb * opts.z, 1) * (coverage * seen * opts.y);
}
)";

// The army mask combines a translucent tint inside the sprite with a thin edge and a faint outer shadow.
const char kArmyHlsl[] = R"(
cbuffer Owned : register(b0) { float4 cam; float4 grid; float4 opts; float4 more; };
Texture2D<float> explored : register(t0);
Texture2D shapes : register(t1);
SamplerState smp : register(s0);
float4 VS(uint id : SV_VertexID) : SV_Position { return float4(float2(id & 1, id >> 1) * float2(2, -2) + float2(-1, 1), 0, 1); }
void Over(inout float4 d, float3 c, float a) { d = float4(c * a + d.rgb * (1 - a), a + d.a * (1 - a)); }
float4 PS(float4 pos : SV_Position) : SV_Target {
	float2 uv = pos.xy * more.xy;
	float4 here = shapes.SampleLevel(smp, uv, 0), sum = here;
	float by = here.a, beyond = 0;
	[unroll] for (int i = 0; i < 8; i++) {
		float2 way;
		sincos(i * 0.7853982, way.y, way.x);
		way *= more.xy * opts.x;
		float4 a = shapes.SampleLevel(smp, uv + way, 0);
		sum += a;
		by = max(by, a.a);
		beyond = max(beyond, shapes.SampleLevel(smp, uv + way * 1.9, 0).a);
	}
	float seen = 1;
	if (opts.w > 0) {
		float2 fogUv = ((pos.xy - cam.yz) / cam.xw - grid.xy) * grid.zw;
		if (any(fogUv < 0) || any(fogUv >= 1)) return 0;
		seen = smoothstep(0, 1, explored.SampleLevel(smp, fogUv, 0));
	}
	float3 color = sum.rgb / max(sum.a, 0.001);
	if (more.z > 0) return float4(color * opts.z, 1) * (saturate((by - here.a) * 1.5) * seen * opts.y);
	float4 c = 0;
	Over(c, 0, 0.3 * saturate(beyond * 1.5) * (1 - by));
	Over(c, color, saturate(by * 1.5) * (1 - here.a));
	Over(c, color, here.a * 0.6);
	c.rgb *= opts.z;
	return c * (seen * opts.y);
}
)";

// A zero alpha marks a two-way cave. Distances are in the game's picture pixels. ndc.z is the clearance at either end,
// look is the brightness, the picture scale, how far the dots have moved and how much of the link shows.
const char kRouteHlsl[] = R"(
cbuffer Sprites : register(b0) { float4 cam; float4 ndc; float4 look; };
struct VIn { float4 ends : ENDS; float4 color : COLOR; uint vid : SV_VertexID; };
struct VOut { float4 pos : SV_Position; float2 p : TEXCOORD0; nointerpolation float2 span : TEXCOORD1; nointerpolation float4 color : COLOR0; };
VOut VS(VIn i) {
	float2 a = i.ends.xy * cam.xw + cam.yz, b = i.ends.zw * cam.xw + cam.yz, d = b - a;
	float len = max(length(d), 0.001), m = 7 * look.y;
	float2 u = d / len, n = float2(-u.y, u.x), k = float2(i.vid & 1, i.vid >> 1);
	float2 q = float2(lerp(-m, len + m, k.x), lerp(-m, m, k.y));
	VOut o;
	o.p = q / look.y;
	o.span = float2(len / look.y, ndc.z);
	o.color = i.color;
	bool hide = o.span.x <= 2 * o.span.y + (i.color.a == 0 ? 14 : 7);
	o.pos = hide ? float4(0, 0, 0, 1) : float4((a + u * q.x + n * q.y) * ndc.xy + float2(-1, 1), 0, 1);
	return o;
}
float Cover(float inside) { return saturate(inside * look.y + 0.5); }
void Over(inout float4 d, float3 c, float a) { d = float4(c * a + d.rgb * (1 - a), a + d.a * (1 - a)); }
float Head(float2 p, float tip, float grow) {
	float l = 10 + 1.6 * grow, w = 4 + grow, x = tip + grow - p.x;
	return Cover(min(l - x, (x * w - abs(p.y) * l) / length(float2(l, w))));
}
float4 PS(VOut i) : SV_Target {
	bool twoWay = i.color.a == 0;
	float start = i.span.y + (twoWay ? 7 : 0), tip = i.span.x - i.span.y, stop = tip - 7;
	float4 c = 0;
	// Of the discs laid every 1.5 pixels by ZoomViewDrawRoutes, only these four can cover this pixel.
	float nearest = floor((i.p.x - start) / 1.5);
	[unroll] for (int j = -1; j <= 2; ++j) {
		float x = start + 1.5 * (nearest + j);
		if (x >= start && x <= stop) Over(c, i.color.rgb, 0.45 * Cover(1.6 - length(i.p - float2(x, 0))));
	}
	float3 light = lerp(i.color.rgb, 1, 0.55);
	float first = start + (twoWay ? fmod((stop - start) * 0.5, 13) : look.z);
	float last = floor((stop - 4 - first) / 13);
	if (last >= 0) {
		float n = clamp(round((i.p.x - first) / 13), 0, last);
		float r = length(i.p - float2(first + 13 * n, 0));
		Over(c, 0, 0.35 * Cover(2.4 - r));
		Over(c, light, 0.95 * Cover(1.9 - r));
	}
	Over(c, 0, 0.4 * Head(i.p, tip, 1.2));
	Over(c, light, Head(i.p, tip, 0));
	if (twoWay) {
		float2 reverse = float2(i.span.x - i.p.x, i.p.y);
		Over(c, 0, 0.4 * Head(reverse, tip, 1.2));
		Over(c, light, Head(reverse, tip, 0));
	}
	c *= look.w;
	c.rgb *= look.x;
	return c;
}
)";

// In back buffer pixels: centre, radius, dark rim. look.y cuts out each click's centre, look.z fades it on Shift release.
const char kDotHlsl[] = R"(
cbuffer Sprites : register(b0) { float4 cam; float4 ndc; float4 look; };
struct VIn { float4 ends : ENDS; float4 color : COLOR; uint vid : SV_VertexID; };
struct VOut { float4 pos : SV_Position; float2 p : TEXCOORD0; nointerpolation float2 size : TEXCOORD1; nointerpolation float3 color : COLOR0; };
VOut VS(VIn i) {
	VOut o;
	o.p = (float2(i.vid & 1, i.vid >> 1) * 2 - 1) * (i.ends.z + i.ends.w + 1);
	o.size = i.ends.zw;
	o.color = i.color.rgb;
	o.pos = float4((i.ends.xy + o.p) * ndc.xy + ndc.zw, 0, 1);
	return o;
}
float4 PS(VOut i) : SV_Target {
	float d = i.size.x - length(i.p);
	if (look.y > 0) d = min(d, look.y - d);
	float body = saturate(d + 0.5), rim = 0.65 * saturate(d + i.size.y + 0.5);
	return float4(i.color * body * look.x, body + rim * (1 - body)) * look.z;
}
)";

struct RouteInstance {
	float ends[4];
	uint32_t rgba;
};
struct QuadConstants {
	float dst[4], src[4], info[4], water[4], map[4], flow[4];
};
struct SpriteConstants {
	float cam[4], ndc[4], look[4], army[4];
};
struct FogConstants {
	float cam[4], grid[4], mode[4];
};
struct OwnedConstants {
	float cam[4], grid[4], opts[4], more[4], rect[4], owner[4];
};

struct ContourTexture {
	std::shared_ptr<const WorldSilhouette> shape;
	int w = 0, h = 0;
	ID3D11ShaderResourceView *srv = nullptr;
};

template <class T> void SafeRelease(T *&p)
{
	if (p) {
		p->Release();
		p = nullptr;
	}
}

struct Resources {
	bool tried = false, ok = false;
	ID3D11Device *dev = nullptr;
	ID3D11VertexShader *quadVs = nullptr, *stripVs = nullptr, *spriteVs = nullptr, *fogVs = nullptr, *routeVs = nullptr, *dotVs = nullptr, *markerVs = nullptr, *armyVs = nullptr, *foamVs = nullptr;
	ID3D11PixelShader *quadPs = nullptr, *stripPs = nullptr, *spritePs = nullptr, *fogPs = nullptr, *routePs = nullptr, *dotPs = nullptr, *markerPs = nullptr, *armyPs = nullptr, *foamPs = nullptr;
	ID3D11InputLayout *stripLayout = nullptr, *spriteLayout = nullptr, *routeLayout = nullptr, *foamLayout = nullptr;
	ID3D11Buffer *quadCb = nullptr, *spriteCb = nullptr, *fogCb = nullptr, *ownedCb = nullptr;
	ID3D11RasterizerState *scissor = nullptr;
	ID3D11BlendState *premultiplied = nullptr, *multiply = nullptr;
	ID3D11SamplerState *linear = nullptr, *point = nullptr, *tiled = nullptr, *tiledPoint = nullptr;
	// The far land (game/worldterrain.h): one texture with every mip level, made again from its strips with GenerateMips.
	DXGI_FORMAT landFormat = DXGI_FORMAT_UNKNOWN;
	int landMaxSide = 0, landTexelBytes = 0;
	size_t landBudget = 0;
	ID3D11Texture2D *land = nullptr;
	ID3D11ShaderResourceView *landSrv = nullptr;
	WorldTerrainLayout landLayout;
	int landStrips = 0;
	bool landDirty = false, landWhole = false;
	int64_t landMipsAt = 0;
	// What moves of it (game/worldwater.h), null while the water is still: the pictures of the waters and the foam, the game's masks, how much
	// water the far land and the strips near the camera show, and the squares with foam.
	std::shared_ptr<const WorldWater> water;
	bool waterTried = false, waterDirty = false;
	ID3D11ShaderResourceView *shallowSrv = nullptr, *deepSrv = nullptr, *foamSrv = nullptr, *maskSrv = nullptr, *farWaterSrv = nullptr, *nearWaterSrv = nullptr;
	ID3D11Texture2D *farWater = nullptr, *nearWater = nullptr;
	// Only a slot explicitly cleared on this texture is known to be dry.
	std::bitset<kWorldNearSlots> drySlots;
	bool nearDry = false;
	ID3D11Buffer *shores = nullptr;
	UINT shoreCount = 0;
	std::vector<WorldTerrainTile> landTaken;
	std::vector<uint32_t> landBgra;
	// The land near the camera: an array of its strips at 1:1.
	ID3D11Texture2D *nearLand = nullptr;
	ID3D11ShaderResourceView *nearSrv = nullptr;
	bool nearTried = false;
	std::vector<WorldNearPiece> nearTaken;
	WorldNearCoverage nearCoverage;
	ID3D11Buffer *landInstances = nullptr;
	UINT landRoom = 0, landCount = 0;
	// The objects: the atlas of their pictures, an array at a time as they come, their palettes, whose they are (WorldSpritesEpoch), and
	// the instances.
	ID3D11Texture2D *atlas[kWorldAtlasArrays] = {}, *palettes = nullptr;
	ID3D11ShaderResourceView *atlasSrv[kWorldAtlasArrays] = {}, *palettesSrv = nullptr;
	int atlasRoom = 0;
	bool atlasFailed = false;
	uint64_t epoch = 0;
	WorldSpriteUploads uploads;
	ID3D11Buffer *sprites = nullptr;
	// What goes over the fog: the supply routes and the selection box's four sides.
	ID3D11Buffer *marks = nullptr, *routes = nullptr, *dots = nullptr;
	UINT markRoom = 0, markCount = 0, routeRoom = 0, routeCount = 0, dotRoom = 0, dotCount = 0;
	// Whose things are: the settlements, and the soldiers with the texture of their shapes, as large as the back buffer.
	std::vector<ContourTexture> contours;
	float contourScaleX = 0, contourScaleY = 0;
	ID3D11Buffer *armies = nullptr;
	UINT armyRoom = 0, armyCount = 0;
	ID3D11Buffer *mules = nullptr;
	UINT muleRoom = 0, muleCount = 0;
	ID3D11ShaderResourceView *shapesSrv = nullptr;
	ID3D11RenderTargetView *shapesRtv = nullptr;
	int shapesW = 0, shapesH = 0;
	// The respawn timers' letters: the texts they are of, their height and where each is in their picture.
	ID3D11ShaderResourceView *labelsSrv = nullptr;
	std::vector<std::string> labelTexts;
	int labelsPx = 0;
	WorldLabels labels;
	UINT spriteRoom = 0, spriteCount = 0;
	uint64_t sceneSerial = 0, frameSerial = 0;
	// The fog: the explored grid and what is seen now, in its cells.
	ID3D11Texture2D *explored = nullptr, *seen = nullptr;
	ID3D11ShaderResourceView *exploredSrv = nullptr, *seenSrv = nullptr;
	std::shared_ptr<const WorldFogGrid> uploadedFog;
	std::vector<uint8_t> fogSoft, fogAcross;
	uint64_t fogEpoch = 0;
	int fogCols = 0, fogRows = 0;
	float fogGrid[4] = {};
	// The match the textures above are of (game/worldzoom.h's WorldZoomMatchSerial).
	uint64_t match = 0;
};
Resources g;

// The far land's mip levels are made again at most this often while its strips come, and once when the last strip is in.
const double kLandMipsEverySeconds = 1.0;
// A buffer of instances is made again smaller when it holds this many and four times what it is given.
const UINT kInstancesKeep = 65536;
// What the far land's texture may take of the card's memory, its mips included.
const size_t kLandBudgetLeast = static_cast<size_t>(171) << 20, kLandBudgetMost = static_cast<size_t>(512) << 20;
// Strips taken from game/worldterrain.h with each frame.
const size_t kLandStripsAFrame = 256;
// Pictures of the objects put on the card with each frame, in bytes; an array of the atlas takes this much.
const size_t kPicturesAFrame = static_cast<size_t>(12) << 20;
const size_t kAtlasArrayBytes = static_cast<size_t>(kWorldAtlasSide) * kWorldAtlasSide * kWorldAtlasArrayPages;
struct Timing {
	int64_t freq = 0, since = 0, total = 0, worst = 0;
	int passes = 0;
	int64_t instances = 0, blobs = 0, blobBytes = 0, strips = 0;
};
Timing g_timing;

void ReleaseWater()
{
	g.drySlots.reset();
	g.nearDry = false;
	SafeRelease(g.shores);
	SafeRelease(g.nearWaterSrv);
	SafeRelease(g.nearWater);
	SafeRelease(g.farWaterSrv);
	SafeRelease(g.farWater);
	SafeRelease(g.maskSrv);
	SafeRelease(g.foamSrv);
	SafeRelease(g.deepSrv);
	SafeRelease(g.shallowSrv);
	g.water.reset();
	g.waterDirty = false;
	g.shoreCount = 0;
}

void ReleaseLand()
{
	g.nearCoverage = {};
	ReleaseWater();
	SafeRelease(g.landSrv);
	SafeRelease(g.land);
	g.landLayout = WorldTerrainLayout();
	g.landStrips = 0;
	g.landDirty = g.landWhole = false;
}

void ReleaseFog()
{
	SafeRelease(g.seenSrv);
	SafeRelease(g.seen);
	SafeRelease(g.exploredSrv);
	SafeRelease(g.explored);
	g.uploadedFog.reset();
	g.fogEpoch = 0;
	g.fogCols = g.fogRows = 0;
}

void ReleaseContours()
{
	for (ContourTexture &entry : g.contours) SafeRelease(entry.srv);
	g.contours.clear();
	g.contourScaleX = g.contourScaleY = 0;
}

void ReleaseShapes()
{
	SafeRelease(g.shapesRtv);
	SafeRelease(g.shapesSrv);
	g.shapesW = g.shapesH = 0;
}

void ReleaseAtlas()
{
	for (int i = 0; i < kWorldAtlasArrays; i++) {
		SafeRelease(g.atlasSrv[i]);
		SafeRelease(g.atlas[i]);
	}
	SafeRelease(g.palettesSrv);
	SafeRelease(g.palettes);
}

// What is kept of a match: its strips near the camera, the instances and the fog. The far land goes with its layout (WorldGpuPump), the
// pictures of its objects with theirs (PumpPictures).
void ReleaseMatch()
{
	ReleaseFog();
	g.fogSoft = std::vector<uint8_t>();
	g.fogAcross = std::vector<uint8_t>();
	ReleaseShapes();
	ReleaseContours();
	SafeRelease(g.armies);
	g.armyRoom = g.armyCount = 0;
	SafeRelease(g.mules);
	g.muleRoom = g.muleCount = 0;
	SafeRelease(g.nearSrv);
	SafeRelease(g.nearLand);
	g.nearCoverage = {};
	g.nearTried = false;
	SafeRelease(g.marks);
	SafeRelease(g.routes);
	SafeRelease(g.dots);
	SafeRelease(g.labelsSrv);
	g.labelTexts.clear();
	g.labelsPx = 0;
	g.markRoom = g.markCount = g.routeRoom = g.routeCount = g.dotRoom = g.dotCount = 0;
	SafeRelease(g.sprites);
	SafeRelease(g.landInstances);
	g.spriteRoom = g.spriteCount = g.landRoom = g.landCount = 0;
	g.sceneSerial = g.frameSerial = 0;
	g.nearTaken = std::vector<WorldNearPiece>();
	g.landTaken = std::vector<WorldTerrainTile>();
	g.landBgra = std::vector<uint32_t>();
}

void ReleaseAll()
{
	ReleaseMatch();
	ReleaseAtlas();
	ReleaseLand();
	SafeRelease(g.tiledPoint);
	SafeRelease(g.tiled);
	SafeRelease(g.point);
	SafeRelease(g.linear);
	SafeRelease(g.multiply);
	SafeRelease(g.premultiplied);
	SafeRelease(g.scissor);
	SafeRelease(g.ownedCb);
	SafeRelease(g.fogCb);
	SafeRelease(g.spriteCb);
	SafeRelease(g.quadCb);
	SafeRelease(g.foamLayout);
	SafeRelease(g.routeLayout);
	SafeRelease(g.spriteLayout);
	SafeRelease(g.stripLayout);
	SafeRelease(g.foamPs);
	SafeRelease(g.armyPs);
	SafeRelease(g.markerPs);
	SafeRelease(g.dotPs);
	SafeRelease(g.routePs);
	SafeRelease(g.fogPs);
	SafeRelease(g.spritePs);
	SafeRelease(g.stripPs);
	SafeRelease(g.quadPs);
	SafeRelease(g.foamVs);
	SafeRelease(g.armyVs);
	SafeRelease(g.markerVs);
	SafeRelease(g.dotVs);
	SafeRelease(g.routeVs);
	SafeRelease(g.fogVs);
	SafeRelease(g.spriteVs);
	SafeRelease(g.stripVs);
	SafeRelease(g.quadVs);
}

ID3DBlob *Compile(const char *source, const char *entry, const char *target)
{
	ID3DBlob *blob = nullptr, *err = nullptr;
	if (FAILED(D3DCompile(source, strlen(source), nullptr, nullptr, nullptr, entry, target, 0, 0, &blob, &err))) {
		LogE("render", "world: error compiling %s: %s", entry, err ? static_cast<const char *>(err->GetBufferPointer()) : "?");
		SafeRelease(blob);
	}
	SafeRelease(err);
	return blob;
}

bool MakeConstants(ID3D11Device *dev, UINT bytes, ID3D11Buffer *&cb)
{
	D3D11_BUFFER_DESC cbd = {};
	cbd.Usage = D3D11_USAGE_DYNAMIC;
	cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
	cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
	cbd.ByteWidth = bytes;
	return SUCCEEDED(dev->CreateBuffer(&cbd, nullptr, &cb));
}

bool Create(ID3D11Device *dev)
{
	ID3DBlob *quadVs = Compile(kQuadHlsl, "VS", "vs_4_0"), *quadPs = Compile(kQuadHlsl, "PS", "ps_4_0");
	ID3DBlob *stripVs = Compile(kStripHlsl, "VS", "vs_4_0"), *stripPs = Compile(kStripHlsl, "PS", "ps_4_0");
	ID3DBlob *spriteVs = Compile(kSpriteHlsl, "VS", "vs_4_0"), *spritePs = Compile(kSpriteHlsl, "PS", "ps_4_0");
	ID3DBlob *fogVs = Compile(kFogHlsl, "VS", "vs_4_0"), *fogPs = Compile(kFogHlsl, "PS", "ps_4_0");
	ID3DBlob *routeVs = Compile(kRouteHlsl, "VS", "vs_4_0"), *routePs = Compile(kRouteHlsl, "PS", "ps_4_0");
	ID3DBlob *dotVs = Compile(kDotHlsl, "VS", "vs_4_0"), *dotPs = Compile(kDotHlsl, "PS", "ps_4_0");
	ID3DBlob *markerVs = Compile(kMarkerHlsl, "VS", "vs_4_0"), *markerPs = Compile(kMarkerHlsl, "PS", "ps_4_0");
	ID3DBlob *armyVs = Compile(kArmyHlsl, "VS", "vs_4_0"), *armyPs = Compile(kArmyHlsl, "PS", "ps_4_0");
	ID3DBlob *foamVs = Compile(kFoamHlsl, "VS", "vs_4_0"), *foamPs = Compile(kFoamHlsl, "PS", "ps_4_0");
	bool ok = foamVs && foamPs && quadVs && quadPs && stripVs && stripPs && spriteVs && spritePs && fogVs && fogPs && routeVs && routePs && dotVs && dotPs && markerVs && markerPs && armyVs && armyPs;
	ok = ok && SUCCEEDED(dev->CreateVertexShader(quadVs->GetBufferPointer(), quadVs->GetBufferSize(), nullptr, &g.quadVs));
	ok = ok && SUCCEEDED(dev->CreatePixelShader(quadPs->GetBufferPointer(), quadPs->GetBufferSize(), nullptr, &g.quadPs));
	ok = ok && SUCCEEDED(dev->CreateVertexShader(stripVs->GetBufferPointer(), stripVs->GetBufferSize(), nullptr, &g.stripVs));
	ok = ok && SUCCEEDED(dev->CreatePixelShader(stripPs->GetBufferPointer(), stripPs->GetBufferSize(), nullptr, &g.stripPs));
	ok = ok && SUCCEEDED(dev->CreateVertexShader(spriteVs->GetBufferPointer(), spriteVs->GetBufferSize(), nullptr, &g.spriteVs));
	ok = ok && SUCCEEDED(dev->CreatePixelShader(spritePs->GetBufferPointer(), spritePs->GetBufferSize(), nullptr, &g.spritePs));
	ok = ok && SUCCEEDED(dev->CreateVertexShader(fogVs->GetBufferPointer(), fogVs->GetBufferSize(), nullptr, &g.fogVs));
	ok = ok && SUCCEEDED(dev->CreatePixelShader(fogPs->GetBufferPointer(), fogPs->GetBufferSize(), nullptr, &g.fogPs));
	ok = ok && SUCCEEDED(dev->CreateVertexShader(routeVs->GetBufferPointer(), routeVs->GetBufferSize(), nullptr, &g.routeVs));
	ok = ok && SUCCEEDED(dev->CreatePixelShader(routePs->GetBufferPointer(), routePs->GetBufferSize(), nullptr, &g.routePs));
	ok = ok && SUCCEEDED(dev->CreateVertexShader(dotVs->GetBufferPointer(), dotVs->GetBufferSize(), nullptr, &g.dotVs));
	ok = ok && SUCCEEDED(dev->CreatePixelShader(dotPs->GetBufferPointer(), dotPs->GetBufferSize(), nullptr, &g.dotPs));
	ok = ok && SUCCEEDED(dev->CreateVertexShader(markerVs->GetBufferPointer(), markerVs->GetBufferSize(), nullptr, &g.markerVs));
	ok = ok && SUCCEEDED(dev->CreatePixelShader(markerPs->GetBufferPointer(), markerPs->GetBufferSize(), nullptr, &g.markerPs));
	ok = ok && SUCCEEDED(dev->CreateVertexShader(armyVs->GetBufferPointer(), armyVs->GetBufferSize(), nullptr, &g.armyVs));
	ok = ok && SUCCEEDED(dev->CreatePixelShader(armyPs->GetBufferPointer(), armyPs->GetBufferSize(), nullptr, &g.armyPs));
	ok = ok && SUCCEEDED(dev->CreateVertexShader(foamVs->GetBufferPointer(), foamVs->GetBufferSize(), nullptr, &g.foamVs));
	ok = ok && SUCCEEDED(dev->CreatePixelShader(foamPs->GetBufferPointer(), foamPs->GetBufferSize(), nullptr, &g.foamPs));
	// One instance a picture: WorldSprite and WorldLandStrip.
	const D3D11_INPUT_ELEMENT_DESC sprite[] = {
		{"RECT", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1},
		{"CELL", 0, DXGI_FORMAT_R16G16B16A16_UINT, 0, 16, D3D11_INPUT_PER_INSTANCE_DATA, 1},
		{"LOOK", 0, DXGI_FORMAT_R8G8B8A8_UINT, 0, 24, D3D11_INPUT_PER_INSTANCE_DATA, 1},
		{"COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 28, D3D11_INPUT_PER_INSTANCE_DATA, 1},
		{"ALPHA", 0, DXGI_FORMAT_R32_FLOAT, 0, 32, D3D11_INPUT_PER_INSTANCE_DATA, 1},
		{"BACK", 0, DXGI_FORMAT_R16G16_SINT, 0, 36, D3D11_INPUT_PER_INSTANCE_DATA, 1},
	};
	const D3D11_INPUT_ELEMENT_DESC strip[] = {
		{"RECT", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1},
		{"SLOT", 0, DXGI_FORMAT_R32_FLOAT, 0, 16, D3D11_INPUT_PER_INSTANCE_DATA, 1},
	};
	const D3D11_INPUT_ELEMENT_DESC foam[] = {
		{"AT", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1},
		{"OF", 0, DXGI_FORMAT_R8G8B8A8_UINT, 0, 8, D3D11_INPUT_PER_INSTANCE_DATA, 1},
	};
	ok = ok && SUCCEEDED(dev->CreateInputLayout(foam, 2, foamVs->GetBufferPointer(), foamVs->GetBufferSize(), &g.foamLayout));
	const D3D11_INPUT_ELEMENT_DESC route[] = {
		{"ENDS", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1},
		{"COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 16, D3D11_INPUT_PER_INSTANCE_DATA, 1},
	};
	ok = ok && SUCCEEDED(dev->CreateInputLayout(route, 2, routeVs->GetBufferPointer(), routeVs->GetBufferSize(), &g.routeLayout));
	ok = ok && SUCCEEDED(dev->CreateInputLayout(sprite, 6, spriteVs->GetBufferPointer(), spriteVs->GetBufferSize(), &g.spriteLayout));
	ok = ok && SUCCEEDED(dev->CreateInputLayout(strip, 2, stripVs->GetBufferPointer(), stripVs->GetBufferSize(), &g.stripLayout));
	for (ID3DBlob *b : {quadVs, quadPs, stripVs, stripPs, spriteVs, spritePs, fogVs, fogPs, routeVs, routePs, dotVs, dotPs, markerVs, markerPs, armyVs, armyPs, foamVs, foamPs}) {
		if (b) b->Release();
	}
	ok = ok && MakeConstants(dev, sizeof(QuadConstants), g.quadCb) && MakeConstants(dev, sizeof(SpriteConstants), g.spriteCb) &&
		MakeConstants(dev, sizeof(FogConstants), g.fogCb) && MakeConstants(dev, sizeof(OwnedConstants), g.ownedCb);

	D3D11_RASTERIZER_DESC rd = {};
	rd.FillMode = D3D11_FILL_SOLID;
	rd.CullMode = D3D11_CULL_NONE;
	rd.DepthClipEnable = TRUE;
	rd.ScissorEnable = TRUE;
	ok = ok && SUCCEEDED(dev->CreateRasterizerState(&rd, &g.scissor));

	D3D11_BLEND_DESC bd = {};
	D3D11_RENDER_TARGET_BLEND_DESC &rt = bd.RenderTarget[0];
	rt.BlendEnable = TRUE;
	rt.SrcBlend = D3D11_BLEND_ONE;
	rt.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
	rt.BlendOp = D3D11_BLEND_OP_ADD;
	rt.SrcBlendAlpha = D3D11_BLEND_ONE;
	rt.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
	rt.BlendOpAlpha = D3D11_BLEND_OP_ADD;
	rt.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
	ok = ok && SUCCEEDED(dev->CreateBlendState(&bd, &g.premultiplied));
	rt.SrcBlend = D3D11_BLEND_ZERO;
	rt.DestBlend = D3D11_BLEND_SRC_COLOR;
	rt.SrcBlendAlpha = D3D11_BLEND_ZERO;
	rt.DestBlendAlpha = D3D11_BLEND_ONE;
	rt.BlendOp = rt.BlendOpAlpha = D3D11_BLEND_OP_ADD;
	ok = ok && SUCCEEDED(dev->CreateBlendState(&bd, &g.multiply));

	D3D11_SAMPLER_DESC smp = {};
	smp.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
	smp.AddressU = smp.AddressV = smp.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
	smp.MaxLOD = D3D11_FLOAT32_MAX;
	ok = ok && SUCCEEDED(dev->CreateSamplerState(&smp, &g.linear));
	// Past one back-buffer pixel a texel, each texel a block: the minification still takes the mip levels.
	smp.Filter = D3D11_FILTER_MIN_LINEAR_MAG_MIP_POINT;
	ok = ok && SUCCEEDED(dev->CreateSamplerState(&smp, &g.point));
	smp.AddressU = smp.AddressV = D3D11_TEXTURE_ADDRESS_WRAP;
	ok = ok && SUCCEEDED(dev->CreateSamplerState(&smp, &g.tiledPoint));
	smp.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
	ok = ok && SUCCEEDED(dev->CreateSamplerState(&smp, &g.tiled));
	if (!ok) ReleaseAll();
	return ok;
}

// The card's own memory, and the system's it may use.
struct CardMemory {
	uint64_t own = 0, shared = 0;
};

CardMemory MemoryOf(ID3D11Device *dev)
{
	CardMemory m;
	IDXGIDevice *dxgi = nullptr;
	IDXGIAdapter *adapter = nullptr;
	if (SUCCEEDED(dev->QueryInterface(__uuidof(IDXGIDevice), reinterpret_cast<void **>(&dxgi))) && SUCCEEDED(dxgi->GetAdapter(&adapter))) {
		DXGI_ADAPTER_DESC d = {};
		if (SUCCEEDED(adapter->GetDesc(&d))) m = {d.DedicatedVideoMemory, d.SharedSystemMemory};
	}
	SafeRelease(adapter);
	SafeRelease(dxgi);
	return m;
}

// What the far land's texture may take: a sixth of the card's own memory, of which this process of 32 bits is told 3 GB at most. From there
// on the largest maps are kept at 1:2, as sharp as the game's own land up to z 0.5.
size_t LandBudget(const CardMemory &m)
{
	return static_cast<size_t>(std::clamp<uint64_t>(m.own / 6, kLandBudgetLeast, kLandBudgetMost));
}

// How many pages of pictures the card is asked to hold: a quarter of its memory (of the half of the system's it may use, when it has
// little of its own), in whole arrays.
int PicturesRoom(const CardMemory &m)
{
	const uint64_t bytes = std::max(m.own, m.shared / 2);
	return static_cast<int>(std::clamp<uint64_t>(bytes / 4 / kAtlasArrayBytes, 1, kWorldAtlasArrays)) * kWorldAtlasArrayPages;
}

bool Ready(ID3D11Device *dev)
{
	if (g.tried) return g.ok && g.dev == dev;
	g.tried = true;
	g.dev = dev;
	g.ok = Create(dev);
	if (g.ok) {
		LARGE_INTEGER f;
		QueryPerformanceFrequency(&f);
		g_timing.freq = f.QuadPart > 0 ? f.QuadPart : 1;
		// The land is kept in the game's own 16-bit format when the card can sample it and make its mips, else in 32 bits.
		const UINT need = D3D11_FORMAT_SUPPORT_TEXTURE2D | D3D11_FORMAT_SUPPORT_SHADER_SAMPLE | D3D11_FORMAT_SUPPORT_RENDER_TARGET | D3D11_FORMAT_SUPPORT_MIP |
			D3D11_FORMAT_SUPPORT_MIP_AUTOGEN;
		int bytes = 0;
		UINT support = 0;
		if (SUCCEEDED(dev->CheckFormatSupport(DXGI_FORMAT_B5G5R5A1_UNORM, &support)) && (support & need) == need) {
			g.landFormat = DXGI_FORMAT_B5G5R5A1_UNORM;
			bytes = 2;
		}
		else if (SUCCEEDED(dev->CheckFormatSupport(DXGI_FORMAT_B8G8R8A8_UNORM, &support)) && (support & need) == need) {
			g.landFormat = DXGI_FORMAT_B8G8R8A8_UNORM;
			bytes = 4;
		}
		const int maxSide = dev->GetFeatureLevel() >= D3D_FEATURE_LEVEL_11_0 ? D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION : 8192;
		const CardMemory memory = MemoryOf(dev);
		g.landMaxSide = bytes ? maxSide : 0;
		g.landTexelBytes = bytes;
		g.landBudget = LandBudget(memory);
		WorldTerrainSetPresenter(g.landMaxSide, g.landTexelBytes, g.landBudget);
		g.atlasRoom = PicturesRoom(memory);
		WorldSpritesSetRoom(g.atlasRoom);
		LogI("render", "world: ready (land in %d-bit texels, up to %d a side and %zu MB; up to %d pages of %d x %d for the objects)", bytes * 8, maxSide,
			g.landBudget >> 20, g.atlasRoom, kWorldAtlasSide, kWorldAtlasSide);
		if (!bytes) LogW("render", "world: the card cannot keep the land with its mips; the land is not drawn");
	}
	else {
		LogE("render", "world: its shaders or states could not be made; the continuous zoom stays off");
		WorldCamSetPresenterReady(false);
	}
	return g.ok;
}

// An R8 texture of w x h for the shaders, empty.
bool MakeTexture(int w, int h, DXGI_FORMAT format, ID3D11Texture2D *&tex, ID3D11ShaderResourceView *&srv)
{
	D3D11_TEXTURE2D_DESC td = {};
	td.Width = w;
	td.Height = h;
	td.MipLevels = 1;
	td.ArraySize = 1;
	td.Format = format;
	td.SampleDesc.Count = 1;
	td.Usage = D3D11_USAGE_DEFAULT;
	td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
	if (FAILED(g.dev->CreateTexture2D(&td, nullptr, &tex)) || FAILED(g.dev->CreateShaderResourceView(tex, nullptr, &srv))) {
		SafeRelease(tex);
		return false;
	}
	return true;
}

// A texture for the layout with every mip level, transparent.
bool MakeLand(ID3D11DeviceContext *ctx, const WorldTerrainLayout &layout)
{
	D3D11_TEXTURE2D_DESC td = {};
	td.Width = layout.w;
	td.Height = layout.h;
	td.MipLevels = 0;
	td.ArraySize = 1;
	td.Format = g.landFormat;
	td.SampleDesc.Count = 1;
	td.Usage = D3D11_USAGE_DEFAULT;
	td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
	td.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
	ID3D11RenderTargetView *rtv = nullptr;
	const bool ok = SUCCEEDED(g.dev->CreateTexture2D(&td, nullptr, &g.land)) && SUCCEEDED(g.dev->CreateShaderResourceView(g.land, nullptr, &g.landSrv)) &&
		SUCCEEDED(g.dev->CreateRenderTargetView(g.land, nullptr, &rtv));
	if (!ok) {
		SafeRelease(g.landSrv);
		SafeRelease(g.land);
		return false;
	}
	const float clear[4] = {0, 0, 0, 0};
	ctx->ClearRenderTargetView(rtv, clear);
	SafeRelease(rtv);
	ctx->GenerateMips(g.landSrv);
	return true;
}

// An array of pictures one under another, each with its mip levels.
bool MakePictures(ID3D11DeviceContext *ctx, int w, int h, int count, DXGI_FORMAT format, const void *texels, UINT pitch, ID3D11ShaderResourceView *&srv)
{
	D3D11_TEXTURE2D_DESC td = {};
	td.Width = static_cast<UINT>(w);
	td.Height = static_cast<UINT>(h);
	td.ArraySize = static_cast<UINT>(count);
	td.Format = format;
	td.SampleDesc.Count = 1;
	td.Usage = D3D11_USAGE_DEFAULT;
	td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
	td.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
	ID3D11Texture2D *texture = nullptr;
	if (FAILED(g.dev->CreateTexture2D(&td, nullptr, &texture))) return false;
	texture->GetDesc(&td);
	D3D11_SHADER_RESOURCE_VIEW_DESC sd = {};
	sd.Format = format;
	sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
	sd.Texture2DArray.MipLevels = td.MipLevels;
	sd.Texture2DArray.ArraySize = td.ArraySize;
	const bool ok = SUCCEEDED(g.dev->CreateShaderResourceView(texture, &sd, &srv));
	for (int i = 0; ok && i < count; i++) {
		ctx->UpdateSubresource(texture, D3D11CalcSubresource(0, static_cast<UINT>(i), td.MipLevels), nullptr,
			static_cast<const uint8_t *>(texels) + static_cast<size_t>(pitch) * h * i, pitch, 0);
	}
	if (ok) ctx->GenerateMips(srv);
	SafeRelease(texture);
	return ok;
}

const void *LandTexels(const std::vector<uint16_t> &texels, UINT &pitchBytes, int w);

bool MakePattern(ID3D11DeviceContext *ctx, const WorldWaterPattern &p, ID3D11ShaderResourceView *&srv)
{
	UINT pitch = 0;
	const void *texels = LandTexels(p.texels, pitch, p.w);
	return MakePictures(ctx, p.w, p.h, p.frames, g.landFormat, texels, pitch, srv);
}

// What moves of the land, on the card. Without it the water stays still.
void MakeWater(ID3D11DeviceContext *ctx, const std::shared_ptr<const WorldWater> &water)
{
	ReleaseWater();
	if (!water) return;
	const WorldWater &w = *water;
	D3D11_TEXTURE2D_DESC td = {};
	td.Width = static_cast<UINT>(w.w);
	td.Height = static_cast<UINT>(w.h);
	td.ArraySize = 1;
	td.Format = DXGI_FORMAT_R8G8_UNORM;
	td.SampleDesc.Count = 1;
	td.Usage = D3D11_USAGE_DEFAULT;
	td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
	td.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
	ID3D11RenderTargetView *rtv = nullptr;
	bool ok = MakePattern(ctx, w.shallow, g.shallowSrv) && MakePattern(ctx, w.deep, g.deepSrv) &&
		SUCCEEDED(g.dev->CreateTexture2D(&td, nullptr, &g.farWater)) && SUCCEEDED(g.dev->CreateShaderResourceView(g.farWater, nullptr, &g.farWaterSrv)) &&
		SUCCEEDED(g.dev->CreateRenderTargetView(g.farWater, nullptr, &rtv));
	if (ok) {
		const float clear[4] = {0, 0, 0, 0};
		ctx->ClearRenderTargetView(rtv, clear);
		ctx->GenerateMips(g.farWaterSrv);
	}
	SafeRelease(rtv);
	td.Width = kWorldNearW / kWaterNearScale;
	td.Height = kWorldNearH / kWaterNearScale;
	td.MipLevels = 1;
	td.ArraySize = kWorldNearSlots;
	td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
	td.MiscFlags = 0;
	ok = ok && SUCCEEDED(g.dev->CreateTexture2D(&td, nullptr, &g.nearWater)) && SUCCEEDED(g.dev->CreateShaderResourceView(g.nearWater, nullptr, &g.nearWaterSrv));
	if (ok && !w.shores.empty()) {
		D3D11_BUFFER_DESC bd = {};
		bd.Usage = D3D11_USAGE_IMMUTABLE;
		bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
		bd.ByteWidth = static_cast<UINT>(w.shores.size() * sizeof(WorldFoam));
		const D3D11_SUBRESOURCE_DATA data = {w.shores.data(), 0, 0};
		ok = MakePattern(ctx, w.foam, g.foamSrv) && MakePictures(ctx, kWaterMaskW, kWaterMaskH, kWaterMasks, DXGI_FORMAT_R8_UNORM, w.masks.data(), kWaterMaskW, g.maskSrv) &&
			SUCCEEDED(g.dev->CreateBuffer(&bd, &data, &g.shores));
		if (ok) g.shoreCount = static_cast<UINT>(w.shores.size());
	}
	if (!ok) {
		ReleaseWater();
		LogE("render", "world: the textures of the water could not be made; it stays still");
		return;
	}
	g.water = water;
	LogD("render", "world: the water is on the card: how much shows of it in %d x %d texels, %u squares with foam", w.w, w.h, g.shoreCount);
}

// The card has no memory for that texture: the land is drawn again for one of half its budget, while that leaves a texture to speak of.
void NoLand(const WorldTerrainLayout &layout)
{
	LogE("render", "world: the land's texture (%d x %d) could not be made with %zu MB", layout.w, layout.h, g.landBudget >> 20);
	if (g.landBudget < static_cast<size_t>(16) << 20) return;
	g.landBudget /= 2;
	WorldTerrainSetPresenter(g.landMaxSide, g.landTexelBytes, g.landBudget);
}

// Only needed on cards that cannot generate mipmaps for 555 textures.
struct LandColors {
	uint32_t bgra[65536] = {};
	LandColors()
	{
		const auto five = [](unsigned v) { return (v * 255 + 15) / 31; };
		for (unsigned p = 0x8000; p < 65536; p++) {
			bgra[p] = 0xff000000u | (five((p >> 10) & 31) << 16) | (five((p >> 5) & 31) << 8) | five(p & 31);
		}
	}
};

// 555 texels with the top bit for land, as the land's texture keeps them.
const void *LandTexels(const std::vector<uint16_t> &texels, UINT &pitchBytes, int w)
{
	if (g.landFormat == DXGI_FORMAT_B5G5R5A1_UNORM) {
		pitchBytes = static_cast<UINT>(w * 2);
		return texels.data();
	}
	static const LandColors colors;
	g.landBgra.resize(texels.size());
	for (size_t i = 0; i < texels.size(); i++) g.landBgra[i] = colors.bgra[texels[i]];
	pitchBytes = static_cast<UINT>(w * 4);
	return g.landBgra.data();
}

void UploadStrip(ID3D11DeviceContext *ctx, const WorldTerrainTile &t)
{
	if (t.w <= 0 || t.h <= 0 || t.x < 0 || t.y < 0 || t.x + t.w > g.landLayout.w || t.y + t.h > g.landLayout.h ||
		t.texels.size() != static_cast<size_t>(t.w) * t.h)
		return;
	const D3D11_BOX box = {static_cast<UINT>(t.x), static_cast<UINT>(t.y), 0, static_cast<UINT>(t.x + t.w), static_cast<UINT>(t.y + t.h), 1};
	UINT pitch = 0;
	const void *texels = LandTexels(t.texels, pitch, t.w);
	ctx->UpdateSubresource(g.land, 0, &box, texels, pitch, 0);
	if (!g.water || t.water.empty() || t.water.size() != static_cast<size_t>(t.waterW) * t.waterH * 2 || t.waterX >= g.water->w || t.waterY >= g.water->h) return;
	const D3D11_BOX shown = {static_cast<UINT>(t.waterX), static_cast<UINT>(t.waterY), 0, static_cast<UINT>(std::min(t.waterX + t.waterW, g.water->w)),
		static_cast<UINT>(std::min(t.waterY + t.waterH, g.water->h)), 1};
	ctx->UpdateSubresource(g.farWater, 0, &shown, t.water.data(), static_cast<UINT>(t.waterW * 2), 0);
	g.waterDirty = true;
}

// The array of the land's strips near the camera, made the first time it is needed.
bool MakeNear()
{
	if (g.nearLand) return true;
	if (g.nearTried || g.landFormat == DXGI_FORMAT_UNKNOWN) return false;
	g.nearTried = true;
	D3D11_TEXTURE2D_DESC td = {};
	td.Width = kWorldNearW;
	td.Height = kWorldNearH;
	td.MipLevels = 1;
	td.ArraySize = kWorldNearSlots;
	td.Format = g.landFormat;
	td.SampleDesc.Count = 1;
	td.Usage = D3D11_USAGE_DEFAULT;
	td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
	if (FAILED(g.dev->CreateTexture2D(&td, nullptr, &g.nearLand)) || FAILED(g.dev->CreateShaderResourceView(g.nearLand, nullptr, &g.nearSrv))) {
		SafeRelease(g.nearLand);
		LogE("render", "world: the array of the land near the camera (%d strips) could not be made; only the far land is drawn", kWorldNearSlots);
		return false;
	}
	WorldTerrainNearMade();
	return true;
}

bool SetConstants(ID3D11DeviceContext *ctx, ID3D11Buffer *cb, const void *data, size_t size)
{
	D3D11_MAPPED_SUBRESOURCE map;
	if (FAILED(ctx->Map(cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &map))) return false;
	memcpy(map.pData, data, size);
	ctx->Unmap(cb, 0);
	return true;
}

void NoteTiming(int64_t ticks)
{
	Timing &t = g_timing;
	LARGE_INTEGER now;
	QueryPerformanceCounter(&now);
	if (!t.since) t.since = now.QuadPart;
	t.passes++;
	t.total += ticks;
	t.worst = std::max(t.worst, ticks);
	t.instances += g.spriteCount;
	if (now.QuadPart - t.since < 10 * t.freq) return;
	LogD("render",
		"world: %d passes in %.1f s, %.0f us on average and %.0f us at most to submit them (CPU time), %lld instances a pass, %lld pictures "
		"(%lld KB) put on the card, %lld strips of land near the camera",
		t.passes, static_cast<double>(now.QuadPart - t.since) / t.freq, 1e6 * static_cast<double>(t.total) / t.passes / t.freq,
		1e6 * static_cast<double>(t.worst) / t.freq, static_cast<long long>(t.instances / t.passes), static_cast<long long>(t.blobs),
		static_cast<long long>(t.blobBytes >> 10), static_cast<long long>(t.strips));
	t = Timing{t.freq, now.QuadPart};
}

// An array of the atlas, or the palettes (empty), made when its first picture comes.
bool MakePages(int array)
{
	if (g.atlas[array]) return true;
	D3D11_TEXTURE2D_DESC td = {};
	td.Width = td.Height = kWorldAtlasSide;
	td.MipLevels = 1;
	td.ArraySize = kWorldAtlasArrayPages;
	td.Format = DXGI_FORMAT_R8_UINT;
	td.SampleDesc.Count = 1;
	td.Usage = D3D11_USAGE_DEFAULT;
	td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
	if (FAILED(g.dev->CreateTexture2D(&td, nullptr, &g.atlas[array])) ||
		FAILED(g.dev->CreateShaderResourceView(g.atlas[array], nullptr, &g.atlasSrv[array]))) {
		SafeRelease(g.atlas[array]);
		return false;
	}
	LogD("render", "world: pictures of the objects: array %d made, %d pages of %d x %d", array, kWorldAtlasArrayPages, kWorldAtlasSide, kWorldAtlasSide);
	return true;
}

void UploadPicture(ID3D11DeviceContext *ctx, WorldSpriteBlob &b)
{
	const WorldAtlasCell &c = b.cell;
	const int stride = c.Stride(), rows = c.Rows();
	if (c.page >= kWorldAtlasPages || stride <= 0 || rows <= 0 || c.x + stride > kWorldAtlasSide || c.y + rows > kWorldAtlasSide ||
		b.texels.size() != static_cast<size_t>(stride) * rows) {
		b.result = -1;
		return;
	}
	const int array = c.page / kWorldAtlasArrayPages;
	if (!MakePages(array)) {
		// What the card holds is all it will: the rest shares it.
		b.result = 0;
		if (g.atlasRoom > array * kWorldAtlasArrayPages) {
			g.atlasRoom = array * kWorldAtlasArrayPages;
			g.atlasFailed = array == 0;
			WorldSpritesSetRoom(g.atlasRoom);
			LogE("render", "world: the card has no memory for array %d of the objects' pictures%s", array, array ? "" : "; the world is not drawn");
		}
		return;
	}
	const D3D11_BOX box = {c.x, c.y, 0, static_cast<UINT>(c.x + stride), static_cast<UINT>(c.y + rows), 1};
	ctx->UpdateSubresource(g.atlas[array], D3D11CalcSubresource(0, c.page % kWorldAtlasArrayPages, 1), &box, b.texels.data(), static_cast<UINT>(stride), 0);
	g_timing.blobs++;
	g_timing.blobBytes += static_cast<int64_t>(b.texels.size());
}

// The pictures unpacked and the palettes made go to the card; those of a match gone are let go.
void PumpPictures(ID3D11DeviceContext *ctx, size_t most)
{
	WorldSpritesTake(most, g.uploads);
	if (g.uploads.epoch != g.epoch) {
		g.epoch = g.uploads.epoch;
		ReleaseAtlas();
	}
	if (!g.uploads.palettes.empty() && !g.palettes &&
		!MakeTexture(256, kWorldPaletteRows, DXGI_FORMAT_B8G8R8A8_UNORM, g.palettes, g.palettesSrv)) {
		static bool said = false;
		if (!said) LogE("render", "world: the texture of the palettes could not be made; the world is not drawn");
		said = true;
		g.atlasFailed = true;
	}
	if (g.palettes) {
		for (const WorldPaletteBlob &p : g.uploads.palettes) {
			if (p.row < 0 || p.row >= kWorldPaletteRows) continue;
			const D3D11_BOX box = {0, static_cast<UINT>(p.row), 0, 256, static_cast<UINT>(p.row + 1), 1};
			ctx->UpdateSubresource(g.palettes, 0, &box, p.bgra, sizeof(p.bgra), 0);
		}
	}
	g.uploads.palettes.clear();
	for (WorldSpriteBlob &b : g.uploads.blobs) UploadPicture(ctx, b);
	WorldSpritesUploaded(g.uploads);
}

// `count` instances of `stride` bytes into a dynamic vertex buffer that grows as needed.
bool FillInstances(ID3D11DeviceContext *ctx, ID3D11Buffer *&vb, UINT &room, const void *data, size_t count, UINT stride, UINT &drawn)
{
	drawn = 0;
	if (!count) return true;
	if (count > 1u << 20) count = 1u << 20;
	if (count > room || (room >= kInstancesKeep && count * 4 < room)) {
		SafeRelease(vb);
		room = 0;
		const UINT want = std::max(static_cast<UINT>(count + count / 2), 1024u);
		D3D11_BUFFER_DESC bd = {};
		bd.Usage = D3D11_USAGE_DYNAMIC;
		bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
		bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
		bd.ByteWidth = want * stride;
		if (FAILED(g.dev->CreateBuffer(&bd, nullptr, &vb))) return false;
		room = want;
	}
	D3D11_MAPPED_SUBRESOURCE map;
	if (FAILED(ctx->Map(vb, 0, D3D11_MAP_WRITE_DISCARD, 0, &map))) return false;
	memcpy(map.pData, data, count * stride);
	ctx->Unmap(vb, 0);
	drawn = static_cast<UINT>(count);
	return true;
}

// Playout can show the previous tick's sprites. The masks must always cover the latest camera and belong to the current player.
bool UpdateFog(ID3D11DeviceContext *ctx, const WorldFrame &frame)
{
	const WorldFogGrid *grid = frame.scene ? frame.scene->explored.get() : nullptr;
	if (!frame.fogShaded || !grid || grid->cols <= 0 || grid->rows <= 0 || grid->cellX <= 0 || grid->cellY <= 0 ||
		grid->explored.size() != static_cast<size_t>(grid->cols) * grid->rows || grid->seen.size() != grid->explored.size()) {
		ReleaseFog();
		return !frame.fogShaded;
	}
	if (g.uploadedFog && g.uploadedFog->id == grid->id && g.fogEpoch == frame.scene->fogEpoch) return true;
	if (grid->cols != g.fogCols || grid->rows != g.fogRows) {
		ReleaseFog();
		if (!MakeTexture(grid->cols, grid->rows, DXGI_FORMAT_R8_UNORM, g.explored, g.exploredSrv) ||
			!MakeTexture(grid->cols, grid->rows, DXGI_FORMAT_R8_UNORM, g.seen, g.seenSrv)) {
			ReleaseFog();
			LogE("render", "world: the textures of the fog (%d x %d) could not be made", grid->cols, grid->rows);
			return false;
		}
		g.fogCols = grid->cols;
		g.fogRows = grid->rows;
	}
	const WorldFogGrid *previous = g.fogEpoch == frame.scene->fogEpoch ? g.uploadedFog.get() : nullptr;
	const auto upload = [&](ID3D11Texture2D *texture, const std::vector<uint8_t> &mask, bool explored) {
		const WorldFogRows band = WorldFogChangedRows(*grid, previous, explored);
		if (band.first == band.end) return;
		// Native ground shades already include exploration, sight falloff and temporal blending.
		if (grid->overview) WorldFogSoften(mask, grid->cols, grid->rows, explored, g.fogSoft, g.fogAcross, band);
		const uint8_t *pixels = grid->overview ? g.fogSoft.data() : mask.data();
		const UINT pitch = static_cast<UINT>(grid->cols);
		const D3D11_BOX box = {0, static_cast<UINT>(band.first), 0, pitch, static_cast<UINT>(band.end), 1};
		ctx->UpdateSubresource(texture, 0, &box, pixels + static_cast<size_t>(band.first) * pitch, pitch, 0);
	};
	upload(g.explored, grid->explored, true);
	upload(g.seen, grid->seen, false);
	g.uploadedFog = frame.scene->explored;
	g.fogEpoch = frame.scene->fogEpoch;
	g.fogGrid[0] = grid->x0;
	g.fogGrid[1] = grid->y0;
	g.fogGrid[2] = 1.0f / (grid->cellX * grid->cols);
	g.fogGrid[3] = 1.0f / (grid->cellY * grid->rows);
	return true;
}

// The palettes of the scene (its pictures are on the card already, WorldGpuPump) and the strips near the camera go to the card, and the
// instances when new.
void PrepareFrame(ID3D11DeviceContext *ctx, const WorldFrame &frame, const WorldScene *scene)
{
	PumpPictures(ctx, 0);
	g.nearTaken.clear();
	WorldTerrainTakeNear(frame.serial, g.nearTaken);
	if (MakeNear()) {
		// When several scenes queued a replacement for the same slot, only the last one can be drawn.
		std::bitset<kWorldNearSlots> uploaded;
		for (auto it = g.nearTaken.rbegin(); it != g.nearTaken.rend(); ++it) {
			const WorldNearPiece &p = *it;
			if (p.slot < 0 || p.slot >= kWorldNearSlots || p.texels.size() != static_cast<size_t>(kWorldNearW) * kWorldNearH) {
				g.nearCoverage = {};
				continue;
			}
			if (uploaded[p.slot]) continue;
			uploaded.set(p.slot);
			UINT pitch = 0;
			const void *texels = LandTexels(p.texels, pitch, kWorldNearW);
			ctx->UpdateSubresource(g.nearLand, D3D11CalcSubresource(0, p.slot, 1), nullptr, texels, pitch, 0);
			g.nearCoverage.Uploaded(p);
			g_timing.strips++;
			if (!g.nearWater) continue;
			static const std::vector<uint8_t> none(static_cast<size_t>(kWorldNearW / kWaterNearScale) * (kWorldNearH / kWaterNearScale) * 2);
			const bool dry = p.water.size() != none.size();
			if (dry && g.drySlots[p.slot]) continue;
			ctx->UpdateSubresource(g.nearWater, D3D11CalcSubresource(0, p.slot, 1), nullptr, dry ? none.data() : p.water.data(), kWorldNearW / kWaterNearScale * 2, 0);
			g.drySlots.set(p.slot, dry);
		}
	}
	g.nearTaken.clear();
	if (frame.serial != g.frameSerial) {
		g.frameSerial = frame.serial;
		g.nearDry = g.nearWater && std::all_of(frame.land.begin(), frame.land.end(), [](const WorldLandStrip &s) {
			return s.slot >= 0 && s.slot < kWorldNearSlots && g.drySlots[static_cast<size_t>(s.slot)];
		});
		if (!FillInstances(ctx, g.landInstances, g.landRoom, frame.land.data(), frame.land.size(), sizeof(WorldLandStrip), g.landCount)) g.landCount = 0;
		g.nearCoverage.SetFrame(g.landLayout.id, frame.land, g.landCount);
	}
	if (!scene) {
		g.spriteCount = g.armyCount = g.muleCount = 0;
		g.sceneSerial = 0;
		return;
	}
	if (scene->serial == g.sceneSerial) return;
	g.sceneSerial = scene->serial;
	if (!FillInstances(ctx, g.sprites, g.spriteRoom, scene->sprites.data(), scene->sprites.size(), sizeof(WorldSprite), g.spriteCount))
		g.spriteCount = 0;
	if (!FillInstances(ctx, g.armies, g.armyRoom, scene->armies.data(), scene->armies.size(), sizeof(WorldSprite), g.armyCount)) g.armyCount = 0;
	if (!FillInstances(ctx, g.mules, g.muleRoom, scene->mules.data(), scene->mules.size(), sizeof(WorldSprite), g.muleCount)) g.muleCount = 0;
}

// Projected pixels to the back buffer's: scale and offset. Past one back-buffer pixel a projected pixel the offset is whole, so every
// texel lands on the same back-buffer pixels as its neighbours.
void CameraConstant(float *out, const WorldGpuTarget &t, const WorldCamSample &cam, bool crisp)
{
	out[0] = cam.zx * t.scale;
	out[1] = t.marginX + (cam.mcx - cam.cx * cam.zx) * t.scale;
	out[2] = t.marginY + (cam.mcy - cam.cy * cam.zy) * t.scale;
	if (crisp) {
		out[1] = std::floor(out[1] + 0.5f);
		out[2] = std::floor(out[2] + 0.5f);
	}
	out[3] = cam.zy * t.scale;
}

// How much of what begins to show at `from` is shown at z, all of it at `whole`.
float ShownAt(float z, float from, float whole) { return std::clamp((from - z) / (from - whole), 0.0f, 1.0f); }

// The frames of the water, and whether it moves, for the land's shaders.
void WaterConstant(float out[4], const WorldWaterNow &now, bool dry = false)
{
	out[0] = static_cast<float>(now.shallow);
	out[1] = static_cast<float>(now.deep);
	out[2] = g.water && !dry && (now.shallow || now.deep) ? 1.0f : 0.0f;
}

// The instances of `vb`: strips of land or (`sprites`) what WorldSprite says, `back` of the way to where each was before.
bool DrawInstances(ID3D11DeviceContext *ctx, const WorldGpuTarget &t, const WorldCamSample &cam, bool crisp, ID3D11Buffer *vb, UINT count, bool sprites,
	float back = 0, bool army = false, const WorldWaterNow *water = nullptr, bool tracking = false)
{
	if (!vb || !count || (!sprites && !g.nearSrv)) return false;
	SpriteConstants c = {};
	CameraConstant(c.cam, t, cam, crisp);
	c.ndc[0] = 2.0f / t.bbW;
	c.ndc[1] = -2.0f / t.bbH;
	c.ndc[2] = -1.0f;
	c.ndc[3] = 1.0f;
	c.look[0] = t.brightness;
	c.look[1] = crisp ? 1.0f : 0.0f;
	c.look[2] = back;
	c.look[3] = sprites && !army && !cam.overview && cam.z > 1.001f ? 1.0f : 0.0f;
	c.army[0] = army ? 1.0f : 0.0f;
	c.army[1] = WorldWildlifeStrength(cam.z);
	c.army[2] = tracking ? 1.0f : 0.0f;
	c.army[3] = std::clamp(cam.mh * t.scale / 960.0f, 1.0f, 1.75f);
	if (water) WaterConstant(c.army, *water, g.nearDry);
	if (!SetConstants(ctx, g.spriteCb, &c, sizeof(c))) return false;
	const UINT stride = sprites ? sizeof(WorldSprite) : sizeof(WorldLandStrip), offset = 0;
	ctx->IASetInputLayout(sprites ? g.spriteLayout : g.stripLayout);
	ctx->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
	ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
	ctx->VSSetShader(sprites ? g.spriteVs : g.stripVs, nullptr, 0);
	ctx->PSSetShader(sprites ? g.spritePs : g.stripPs, nullptr, 0);
	ctx->VSSetConstantBuffers(0, 1, &g.spriteCb);
	ctx->PSSetConstantBuffers(0, 1, &g.spriteCb);
	ID3D11ShaderResourceView *srvs[1 + kWorldAtlasArrays] = {sprites ? g.palettesSrv : g.nearSrv};
	if (sprites) {
		std::copy(g.atlasSrv, g.atlasSrv + kWorldAtlasArrays, srvs + 1);
	}
	else {
		srvs[1] = g.nearWaterSrv;
		srvs[2] = g.shallowSrv;
		srvs[3] = g.deepSrv;
	}
	ctx->PSSetShaderResources(0, 1 + kWorldAtlasArrays, srvs);
	ID3D11SamplerState *samplers[3] = {crisp ? g.point : g.linear, crisp ? g.tiledPoint : g.tiled, g.linear};
	ctx->PSSetSamplers(0, 3, samplers);
	ctx->OMSetBlendState(g.premultiplied, nullptr, 0xffffffffu);
	ctx->DrawInstanced(4, count, 0, 0);
	ID3D11Buffer *nothing = nullptr;
	const UINT zero = 0;
	ctx->IASetVertexBuffers(0, 1, &nothing, &zero, &zero);
	ctx->IASetInputLayout(nullptr);
	return true;
}

// The foam of the shores, at the frame of now.
void DrawFoam(ID3D11DeviceContext *ctx, const WorldGpuTarget &t, const WorldCamSample &cam, bool crisp, const WorldWaterNow &now)
{
	if (!g.water || !g.shoreCount) return;
	SpriteConstants c = {};
	CameraConstant(c.cam, t, cam, crisp);
	c.ndc[0] = 2.0f / t.bbW;
	c.ndc[1] = -2.0f / t.bbH;
	c.ndc[2] = -1.0f;
	c.ndc[3] = 1.0f;
	c.look[0] = t.brightness;
	c.look[1] = crisp ? 1.0f : 0.0f;
	c.army[0] = static_cast<float>((kFoamFirstGroup + 2 * now.foam) * 16);
	if (!SetConstants(ctx, g.spriteCb, &c, sizeof(c))) return;
	const UINT stride = sizeof(WorldFoam), offset = 0;
	ctx->IASetInputLayout(g.foamLayout);
	ctx->IASetVertexBuffers(0, 1, &g.shores, &stride, &offset);
	ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
	ctx->VSSetShader(g.foamVs, nullptr, 0);
	ctx->PSSetShader(g.foamPs, nullptr, 0);
	ctx->VSSetConstantBuffers(0, 1, &g.spriteCb);
	ctx->PSSetConstantBuffers(0, 1, &g.spriteCb);
	ID3D11ShaderResourceView *srvs[2] = {g.maskSrv, g.foamSrv};
	ctx->PSSetShaderResources(0, 2, srvs);
	ID3D11SamplerState *samplers[2] = {g.linear, crisp ? g.tiledPoint : g.tiled};
	ctx->PSSetSamplers(0, 2, samplers);
	ctx->OMSetBlendState(g.premultiplied, nullptr, 0xffffffffu);
	ctx->DrawInstanced(4, g.shoreCount, 0, 0);
	ID3D11Buffer *nothing = nullptr;
	const UINT zero = 0;
	ctx->IASetVertexBuffers(0, 1, &nothing, &zero, &zero);
	ctx->IASetInputLayout(nullptr);
}

void DrawFog(ID3D11DeviceContext *ctx)
{
	ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
	ctx->VSSetShader(g.fogVs, nullptr, 0);
	ctx->PSSetShader(g.fogPs, nullptr, 0);
	ctx->VSSetConstantBuffers(0, 1, &g.fogCb);
	ctx->PSSetConstantBuffers(0, 1, &g.fogCb);
	ID3D11ShaderResourceView *fog[2] = {g.exploredSrv, g.seenSrv};
	ctx->PSSetShaderResources(0, 2, fog);
	ctx->PSSetSamplers(0, 1, &g.linear);
	ctx->OMSetBlendState(g.multiply, nullptr, 0xffffffffu);
	ctx->Draw(4, 0);
}

// The texture of the shapes, as large as the back buffer.
bool MakeShapes(int w, int h)
{
	if (g.shapesRtv && g.shapesW == w && g.shapesH == h) return true;
	// One that could not be made is not tried again with each frame.
	if (g.shapesW == w && g.shapesH == h) return false;
	ReleaseShapes();
	g.shapesW = w;
	g.shapesH = h;
	D3D11_TEXTURE2D_DESC td = {};
	td.Width = static_cast<UINT>(w);
	td.Height = static_cast<UINT>(h);
	td.MipLevels = 1;
	td.ArraySize = 1;
	td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
	td.SampleDesc.Count = 1;
	td.Usage = D3D11_USAGE_DEFAULT;
	td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
	ID3D11Texture2D *texture = nullptr;
	const bool ok = SUCCEEDED(g.dev->CreateTexture2D(&td, nullptr, &texture)) && SUCCEEDED(g.dev->CreateShaderResourceView(texture, nullptr, &g.shapesSrv)) &&
		SUCCEEDED(g.dev->CreateRenderTargetView(texture, nullptr, &g.shapesRtv));
	SafeRelease(texture);
	if (!ok) {
		SafeRelease(g.shapesRtv);
		SafeRelease(g.shapesSrv);
		LogE("render", "world: the texture of the armies' shapes (%d x %d) could not be made; whose they are is not drawn", w, h);
	}
	return ok;
}

float OverviewScale(const WorldCamSample &cam)
{
	return WorldCamMapZoom(cam.mw, cam.mh, cam.bounds[2] - cam.bounds[0], cam.bounds[3] - cam.bounds[1]);
}

float ArmiesShown(const WorldCamSample &cam)
{
	return WorldCamWholeMap(cam.z, OverviewScale(cam)) ? 1.0f : ShownAt(cam.z, kWorldArmiesFromZ, kWorldArmiesWholeZ);
}

// Armies and mules reuse one mask, each with its own stroke.
bool DrawShapes(ID3D11DeviceContext *ctx, const WorldGpuTarget &t, const WorldCamSample &cam, bool crisp, float back,
	ID3D11Buffer *sprites, UINT count)
{
	if (!count || ArmiesShown(cam) <= 0 || !MakeShapes(t.bbW, t.bbH)) return false;
	const float clear[4] = {0, 0, 0, 0};
	ID3D11ShaderResourceView *none[2] = {};
	ctx->PSSetShaderResources(0, 2, none);
	ctx->ClearRenderTargetView(g.shapesRtv, clear);
	ctx->OMSetRenderTargets(1, &g.shapesRtv, nullptr);
	DrawInstances(ctx, t, cam, crisp, sprites, count, true, back, true);
	return true;
}

// The markers and the army outlines use the same camera and exploration grid.
OwnedConstants OwnedAt(const WorldGpuTarget &t, const WorldCamSample &cam, bool crisp, bool fogged, float opacity)
{
	OwnedConstants c = {};
	CameraConstant(c.cam, t, cam, crisp);
	if (fogged) memcpy(c.grid, g.fogGrid, sizeof(c.grid));
	c.opts[0] = 1.1f * std::max(t.scale, 0.75f);
	c.opts[1] = opacity;
	c.opts[2] = t.brightness;
	c.opts[3] = fogged ? 1.0f : 0.0f;
	c.more[0] = 1.0f / t.bbW;
	c.more[1] = 1.0f / t.bbH;
	return c;
}

// Only the silhouette and the overview scale determine the coverage. Capturing a settlement reuses it with a new player colour.
ID3D11ShaderResourceView *ContourFor(const WorldMarker &marker, int w, int h)
{
	for (auto &entry : g.contours) {
		if (entry.shape == marker.shape && entry.w == w && entry.h == h) return entry.srv;
	}
	const WorldContour mask = MakeWorldContour(marker.shape.get(), w, h);
	g.contours.push_back({marker.shape, w, h});
	if (mask.pixels.empty()) return nullptr;
	D3D11_TEXTURE2D_DESC td = {};
	td.Width = mask.w;
	td.Height = mask.h;
	td.MipLevels = td.ArraySize = td.SampleDesc.Count = 1;
	td.Format = DXGI_FORMAT_R8G8_UNORM;
	td.Usage = D3D11_USAGE_IMMUTABLE;
	td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
	const D3D11_SUBRESOURCE_DATA data = {mask.pixels.data(), static_cast<UINT>(mask.w * 2), 0};
	ID3D11Texture2D *texture = nullptr;
	if (FAILED(g.dev->CreateTexture2D(&td, &data, &texture))) return nullptr;
	auto &entry = g.contours.back();
	g.dev->CreateShaderResourceView(texture, nullptr, &entry.srv);
	SafeRelease(texture);
	return entry.srv;
}

void DrawMarkers(ID3D11DeviceContext *ctx, const WorldGpuTarget &t, const WorldCamSample &cam, bool crisp, bool fogged, const std::vector<WorldMarker> &markers)
{
	if (markers.empty()) return;
	const float whole = OverviewScale(cam);
	const float shown = WorldCamWholeMap(cam.z, whole) ? 1.0f : ShownAt(cam.z, kWorldMarkersFromZ, kWorldMarkersWholeZ);
	if (shown <= 0) return;
	const float scaleX = (cam.overview ? cam.zx : whole) * t.scale;
	const float scaleY = (cam.overview ? cam.zy : whole) * t.scale;
	if (g.contourScaleX != scaleX || g.contourScaleY != scaleY) {
		ReleaseContours();
		g.contourScaleX = scaleX;
		g.contourScaleY = scaleY;
	}
	OwnedConstants c = OwnedAt(t, cam, crisp, fogged, shown);
	ctx->IASetInputLayout(nullptr);
	ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
	ctx->VSSetShader(g.markerVs, nullptr, 0);
	ctx->PSSetShader(g.markerPs, nullptr, 0);
	ctx->VSSetConstantBuffers(0, 1, &g.ownedCb);
	ctx->PSSetConstantBuffers(0, 1, &g.ownedCb);
	if (fogged) ctx->PSSetShaderResources(0, 1, &g.exploredSrv);
	ctx->PSSetSamplers(0, 1, &g.linear);
	ctx->OMSetBlendState(g.premultiplied, nullptr, 0xffffffffu);
	for (const WorldMarker &m : markers) {
		// Cap the texture resolution without shrinking its footprint on a large display.
		const float pixelsX = std::max(std::ceil((m.right - m.left) * scaleX), 4.0f);
		const float pixelsY = std::max(std::ceil((m.bottom - m.top) * scaleY), 4.0f);
		const int w = static_cast<int>(std::min(pixelsX, 512.0f)), h = static_cast<int>(std::min(pixelsY, 512.0f));
		const float cx = (m.left + m.right) * 0.5f * c.cam[0] + c.cam[1], cy = (m.top + m.bottom) * 0.5f * c.cam[3] + c.cam[2];
		// The contour's six padding pixels on either side are outside the building.
		const float width = (w + 12) * (pixelsX / w) * (c.cam[0] / scaleX), height = (h + 12) * (pixelsY / h) * (c.cam[3] / scaleY);
		c.rect[0] = std::round(cx - width * 0.5f);
		c.rect[1] = std::round(cy - height * 0.5f);
		c.rect[2] = c.rect[0] + width;
		c.rect[3] = c.rect[1] + height;
		if (c.rect[2] <= 0 || c.rect[3] <= 0 || c.rect[0] >= t.bbW || c.rect[1] >= t.bbH) continue;
		ID3D11ShaderResourceView *mask = ContourFor(m, w, h);
		if (!mask) continue;
		for (int k = 0; k < 3; k++) c.owner[k] = ((m.color >> (8 * k)) & 255) / 255.0f;
		c.owner[3] = m.neutral ? 0.0f : 1.0f;
		if (!SetConstants(ctx, g.ownedCb, &c, sizeof(c))) break;
		ctx->PSSetShaderResources(1, 1, &mask);
		ctx->Draw(4, 0);
	}
	ID3D11ShaderResourceView *none = nullptr;
	ctx->PSSetShaderResources(1, 1, &none);
}

void DrawArmies(ID3D11DeviceContext *ctx, const WorldGpuTarget &t, const WorldCamSample &cam, bool crisp, bool fogged,
	const WorldArmyBounds &bounds, const D3D11_RECT &scissor, bool thin)
{
	const float shown = ArmiesShown(cam);
	OwnedConstants c = OwnedAt(t, cam, crisp, fogged, shown);
	if (thin) {
		c.opts[0] = std::clamp(0.85f * t.scale, 0.75f, 1.0f);
		c.opts[1] *= 0.78f;
		c.more[2] = 1;
	}
	const auto area = bounds.OnScreen(c.cam, c.opts[0]);
	const D3D11_RECT box = {area.left, area.top, area.right, area.bottom};
	D3D11_RECT clip;
	if (!IntersectRect(&clip, &scissor, &box)) return;
	if (!SetConstants(ctx, g.ownedCb, &c, sizeof(c))) return;
	ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
	ctx->VSSetShader(g.armyVs, nullptr, 0);
	ctx->PSSetShader(g.armyPs, nullptr, 0);
	ctx->PSSetConstantBuffers(0, 1, &g.ownedCb);
	ID3D11ShaderResourceView *srvs[2] = {fogged ? g.exploredSrv : nullptr, g.shapesSrv};
	ctx->PSSetShaderResources(0, 2, srvs);
	ctx->PSSetSamplers(0, 1, &g.linear);
	ctx->OMSetBlendState(g.premultiplied, nullptr, 0xffffffffu);
	const bool cropped = !EqualRect(&clip, &scissor);
	if (cropped) ctx->RSSetScissorRects(1, &clip);
	ctx->Draw(4, 0);
	if (cropped) ctx->RSSetScissorRects(1, &scissor);
	// Freed for the next frame's shapes.
	ID3D11ShaderResourceView *none[2] = {};
	ctx->PSSetShaderResources(0, 2, none);
}

void DrawRoutes(ID3D11DeviceContext *ctx, const WorldGpuTarget &t, const WorldCamSample &cam, const std::vector<SupplyRoute> &routes)
{
	const float shown = cam.overview ? 1.0f : std::clamp((kWorldMarksFromZ - cam.z) * 10, 0.0f, 1.0f);
	if (routes.empty() || shown <= 0) return;
	std::vector<RouteInstance> ends;
	for (const SupplyRoute &r : routes) {
		ends.push_back({{static_cast<float>(r.ax), static_cast<float>(r.ay), static_cast<float>(r.bx), static_cast<float>(r.by)},
			(r.twoWay ? 0u : 0xff000000u) | (r.rgb & 0xff) << 16 | (r.rgb & 0xff00) | (r.rgb >> 16 & 0xff)});
	}
	if (!FillInstances(ctx, g.routes, g.routeRoom, ends.data(), ends.size(), sizeof(RouteInstance), g.routeCount)) return;
	SpriteConstants c = {};
	CameraConstant(c.cam, t, cam, false);
	c.ndc[0] = 2.0f / t.bbW;
	c.ndc[1] = -2.0f / t.bbH;
	c.ndc[2] = std::max(9.0f, t.fh / 70.0f);
	c.look[0] = t.brightness;
	c.look[1] = std::max(t.scale, 0.5f);
	c.look[2] = static_cast<float>(GetTickCount64() % 1000) * (13.0f / 1000.0f);
	c.look[3] = shown;
	if (!SetConstants(ctx, g.spriteCb, &c, sizeof(c))) return;
	const UINT stride = sizeof(RouteInstance), offset = 0;
	ctx->IASetInputLayout(g.routeLayout);
	ctx->IASetVertexBuffers(0, 1, &g.routes, &stride, &offset);
	ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
	ctx->VSSetShader(g.routeVs, nullptr, 0);
	ctx->PSSetShader(g.routePs, nullptr, 0);
	ctx->VSSetConstantBuffers(0, 1, &g.spriteCb);
	ctx->PSSetConstantBuffers(0, 1, &g.spriteCb);
	ctx->OMSetBlendState(g.premultiplied, nullptr, 0xffffffffu);
	ctx->DrawInstanced(4, g.routeCount, 0, 0);
	ID3D11Buffer *nothing = nullptr;
	const UINT zero = 0;
	ctx->IASetVertexBuffers(0, 1, &nothing, &zero, &zero);
	ctx->IASetInputLayout(nullptr);
}

void DrawCircles(ID3D11DeviceContext *ctx, const WorldGpuTarget &t, const std::vector<RouteInstance> &dots, float thickness, float opacity)
{
	if (!FillInstances(ctx, g.dots, g.dotRoom, dots.data(), dots.size(), sizeof(RouteInstance), g.dotCount) || !g.dotCount) return;
	SpriteConstants c = {};
	c.ndc[0] = 2.0f / t.bbW;
	c.ndc[1] = -2.0f / t.bbH;
	c.ndc[2] = -1.0f;
	c.ndc[3] = 1.0f;
	c.look[0] = t.brightness;
	c.look[1] = thickness;
	c.look[2] = opacity;
	if (!SetConstants(ctx, g.spriteCb, &c, sizeof(c))) return;
	const UINT stride = sizeof(RouteInstance), offset = 0;
	ctx->IASetInputLayout(g.routeLayout);
	ctx->IASetVertexBuffers(0, 1, &g.dots, &stride, &offset);
	ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
	ctx->VSSetShader(g.dotVs, nullptr, 0);
	ctx->PSSetShader(g.dotPs, nullptr, 0);
	ctx->VSSetConstantBuffers(0, 1, &g.spriteCb);
	ctx->PSSetConstantBuffers(0, 1, &g.spriteCb);
	ctx->OMSetBlendState(g.premultiplied, nullptr, 0xffffffffu);
	ctx->DrawInstanced(4, g.dotCount, 0, 0);
	ID3D11Buffer *nothing = nullptr;
	const UINT zero = 0;
	ctx->IASetVertexBuffers(0, 1, &nothing, &zero, &zero);
	ctx->IASetInputLayout(nullptr);
}

// Pulses stay the same size on screen at any zoom. If paths are enabled instead, count dots back from each end so they stay on the land.
void DrawUnitRoutes(ID3D11DeviceContext *ctx, const WorldGpuTarget &t, const WorldCamSample &cam, const WorldFrame &frame)
{
	if (cam.z <= 0 || t.scale <= 0) return;
	const float px = std::max(t.scale, 0.5f), gap = 9 * px, clear = 14 * px, dotR = 1.7f * px, stopR = 4.2f * px, rim = 1.0f * px;
	const uint32_t color = frame.unitRoutes ? 0xff46c8ffu : 0xff9eeeffu;
	float cc[4];
	CameraConstant(cc, t, cam, false);
	std::vector<RouteInstance> dots;
	const auto add = [&](float x, float y, float r) {
		const float m = r + rim + 1;
		if (x < -m || y < -m || x > t.bbW + m || y > t.bbH + m) return;
		dots.push_back({{x, y, r, rim}, color});
	};
	const uint32_t now = GetTickCount();
	for (const auto &point : frame.orderClicks.points) {
		const float pulse = std::max(0.0f, 1.0f - (now - point.at) / 280.0f);
		add(point.x * cc[0] + cc[1], point.y * cc[3] + cc[2], (7 + 8 * pulse) * px);
	}
	const auto addRoute = [&](const UnitRoute &route) {
		if (route.size() < 2) return;
		const float sx = route[0].x * cc[0] + cc[1], sy = route[0].y * cc[3] + cc[2];
		float left = gap, bx = 0, by = 0;
		for (size_t i = route.size(); i-- > 0;) {
			const float ax = route[i].x * cc[0] + cc[1], ay = route[i].y * cc[3] + cc[2];
			if (i + 1 < route.size()) {
				const float dx = ax - bx, dy = ay - by, length = std::sqrt(dx * dx + dy * dy);
				for (; left <= length && length > 0; left += gap) {
					const float x = bx + dx * left / length, y = by + dy * left / length;
					const float ox = x - sx, oy = y - sy;
					if (ox * ox + oy * oy >= clear * clear) add(x, y, dotR);
				}
				left -= length;
			}
			if (route[i].stop) {
				add(ax, ay, stopR);
				left = stopR + gap;
			}
			bx = ax;
			by = ay;
		}
	};
	if (frame.unitRoutes) {
		for (const UnitRoute &route : *frame.unitRoutes) addRoute(route);
	}
	DrawCircles(ctx, t, dots, frame.unitRoutes ? 0.0f : 2.0f * px, frame.orderClicks.Opacity(now));
}

// Strategic icons stay the same size on screen. Hunger follows the soldier at any zoom.
void DrawIcons(ID3D11DeviceContext *ctx, const WorldGpuTarget &t, const WorldCamSample &cam, const std::vector<WorldIcon> &icons, float back)
{
	const float shown = std::clamp((kWorldMarksFromZ - cam.z) * 10, 0.0f, 1.0f);
	if (icons.empty() || t.scale <= 0) return;
	if (shown <= 0 && std::none_of(icons.begin(), icons.end(), [](const WorldIcon &i) { return i.hunger; })) return;
	std::vector<WorldSprite> placed;
	placed.reserve(icons.size());
	for (const WorldIcon &i : icons) placed.push_back(i.Placed(cam, back, shown));
	const auto overlaps = [](const WorldSprite &a, const WorldSprite &b) {
		return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
	};
	std::vector<WorldSprite> drawn;
	for (size_t i = 0; i < icons.size(); i++) {
		const WorldSprite &a = placed[i];
		if (icons[i].hunger || a.w <= 0 || a.alpha <= 0) continue;
		bool hidden = false;
		for (size_t j = 0; !hidden && !icons[i].note && j < icons.size(); j++) {
			hidden = !icons[j].note && !icons[j].hunger && icons[i].priority < icons[j].priority && overlaps(a, placed[j]);
		}
		if (!hidden) drawn.push_back(a);
	}
	// Nearby armies keep their separate alerts even when their screen rectangles overlap.
	for (size_t i = 0; i < icons.size(); i++) {
		const WorldSprite &a = placed[i];
		if (icons[i].hunger && a.w > 0 && a.alpha > 0) drawn.push_back(a);
	}
	if (!FillInstances(ctx, g.marks, g.markRoom, drawn.data(), drawn.size(), sizeof(WorldSprite), g.markCount)) return;
	// A camera that shows logical pixels as they are.
	WorldCamSample screen = cam;
	screen.z = screen.zx = screen.zy = 1;
	screen.cx = cam.mcx;
	screen.cy = cam.mcy;
	DrawInstances(ctx, t, screen, t.scale >= 0.999f, g.marks, g.markCount, true);
}

// Use the two overview scales separately. The border is one screen pixel at minimum even on wide displays.
void DrawGroundRect(ID3D11DeviceContext *ctx, const WorldGpuTarget &t, const WorldCamSample &cam, const float *rect)
{
	if (t.scale <= 0 || cam.zx <= 0 || cam.zy <= 0) return;
	const float px = std::max(1.0f, t.scale) / t.scale;
	const float dx = px / cam.zx, dy = px / cam.zy;
	const float l = rect[0], top = rect[1], r = rect[2], b = rect[3];
	if (r - l < 6 * dx || b - top < 6 * dy) return;
	WorldSprite lines[8];
	const auto border = [&](int start, float inset, float width, uint32_t color) {
		const float x = l + inset * dx, y = top + inset * dy;
		const float w = r - x - inset * dx, h = b - y - inset * dy;
		const float sides[4][4] = {{x, y, w, width * dy}, {x, y + h - width * dy, w, width * dy},
			{x, y, width * dx, h}, {x + w - width * dx, y, width * dx, h}};
		for (int i = 0; i < 4; i++) {
			auto &s = lines[start + i];
			s.x = sides[i][0];
			s.y = sides[i][1];
			s.w = sides[i][2];
			s.h = sides[i][3];
			s.color = color;
		}
	};
	border(0, 0, 3, 0xb0000000u);
	border(4, 1, 1, 0xffffffffu);
	if (FillInstances(ctx, g.marks, g.markRoom, lines, 8, sizeof(WorldSprite), g.markCount))
		DrawInstances(ctx, t, cam, false, g.marks, g.markCount, true);
}

// The game's selection box (projected, inclusive): its four sides in white, each a logical pixel wide (at least a pixel of the back
// buffer), over the world and its fog as the game drew it last in its map view.
void DrawBox(ID3D11DeviceContext *ctx, const WorldGpuTarget &t, const WorldCamSample &cam, bool crisp, const float *box)
{
	if (cam.z <= 0 || t.scale <= 0) return;
	const float w = std::max(1.0f, t.scale) / (cam.z * t.scale);
	const float l = box[0], top = box[1], r = box[2] + 1, b = box[3] + 1;
	const float sides[4][4] = {{l, top, r - l, w}, {l, b - w, r - l, w}, {l, top, w, b - top}, {r - w, top, w, b - top}};
	WorldSprite lines[4];
	for (int i = 0; i < 4; i++) {
		WorldSprite &s = lines[i];
		s.x = sides[i][0];
		s.y = sides[i][1];
		s.w = std::max(sides[i][2], w);
		s.h = std::max(sides[i][3], w);
		s.kind = kSpriteFill;
		s.color = 0xffffffffu;
	}
	if (!FillInstances(ctx, g.marks, g.markRoom, lines, 4, sizeof(WorldSprite), g.markCount)) return;
	DrawInstances(ctx, t, cam, crisp, g.marks, g.markCount, true);
}

void DrawQuad(ID3D11DeviceContext *ctx, const QuadConstants &c, ID3D11ShaderResourceView *srv, ID3D11BlendState *blend)
{
	if (!SetConstants(ctx, g.quadCb, &c, sizeof(c))) return;
	ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
	ctx->VSSetShader(g.quadVs, nullptr, 0);
	ctx->PSSetShader(g.quadPs, nullptr, 0);
	ctx->VSSetConstantBuffers(0, 1, &g.quadCb);
	ctx->PSSetConstantBuffers(0, 1, &g.quadCb);
	if (srv) ctx->PSSetShaderResources(0, 1, &srv);
	ctx->PSSetSamplers(0, 1, &g.linear);
	ctx->OMSetBlendState(blend, nullptr, 0xffffffffu);
	ctx->Draw(4, 0);
}

// The timers' letters on the card, made again when a text or their height changes (about once a second while they show).
bool MakeLabels(const std::vector<WorldTimer> &timers, int px)
{
	std::vector<std::string> texts;
	for (const WorldTimer &timer : timers) texts.push_back(timer.text);
	if (g.labelsPx == px && g.labelTexts == texts) return g.labelsSrv != nullptr;
	g.labelTexts = std::move(texts);
	g.labelsPx = px;
	SafeRelease(g.labelsSrv);
	if (!WorldLabelsMake(g.labelTexts, px, g.labels)) return false;
	D3D11_TEXTURE2D_DESC td = {};
	td.Width = static_cast<UINT>(g.labels.w);
	td.Height = static_cast<UINT>(g.labels.h);
	td.MipLevels = 1;
	td.ArraySize = 1;
	td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
	td.SampleDesc.Count = 1;
	td.Usage = D3D11_USAGE_IMMUTABLE;
	td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
	const D3D11_SUBRESOURCE_DATA data = {g.labels.pixels.data(), static_cast<UINT>(g.labels.w * 4), 0};
	ID3D11Texture2D *texture = nullptr;
	const bool ok = SUCCEEDED(g.dev->CreateTexture2D(&td, &data, &texture)) && SUCCEEDED(g.dev->CreateShaderResourceView(texture, nullptr, &g.labelsSrv));
	SafeRelease(texture);
	return ok;
}

// Each timer over its site, as tall on screen at any z as the names of the chat's marks, on whole pixels of the back buffer.
void DrawTimers(ID3D11DeviceContext *ctx, const WorldGpuTarget &t, const WorldCamSample &cam, const std::vector<WorldTimer> &timers)
{
	if (timers.empty() || !WorldTimersVisible(cam.z, cam.overview)) return;
	const float size = 15 * std::clamp(t.fh / 880.0f, 0.85f, 1.3f);
	if (!MakeLabels(timers, std::max(8, static_cast<int>(size * t.scale + 0.5f)))) return;
	float at[4];
	CameraConstant(at, t, cam, false);
	for (size_t i = 0; i < timers.size() && i < g.labels.cells.size(); i++) {
		const WorldLabels::Cell &cell = g.labels.cells[i];
		const float w = static_cast<float>(cell.w), h = static_cast<float>(g.labels.cellH);
		const float x = std::floor(timers[i].x * at[0] + at[1] - w / 2 + 0.5f), y = std::floor(timers[i].y * at[3] + at[2] - h - 8 * t.scale + 0.5f);
		if (x + w < 0 || y + h < 0 || x >= t.bbW || y >= t.bbH) continue;
		const float tw = static_cast<float>(g.labels.w), th = static_cast<float>(g.labels.h);
		const QuadConstants c = {{x * 2 / t.bbW - 1, 1 - y * 2 / t.bbH, (x + w) * 2 / t.bbW - 1, 1 - (y + h) * 2 / t.bbH},
			{cell.x / tw, cell.y / th, (cell.x + w) / tw, (cell.y + h) / th}, {tw, th, 0, t.brightness}};
		DrawQuad(ctx, c, g.labelsSrv, g.premultiplied);
	}
}
}

bool WorldGpuFits(const WorldFrame &frame, int fw, int fh)
{
	return frame.map.left >= 0 && frame.map.top >= 0 && frame.map.right <= fw && frame.map.bottom <= fh && frame.map.right > frame.map.left &&
		frame.map.bottom > frame.map.top;
}

void WorldGpuPump(ID3D11Device *dev, ID3D11DeviceContext *ctx)
{
	if (!Ready(dev)) return;
	const uint64_t match = WorldZoomMatchSerial();
	if (match != g.match) {
		g.match = match;
		ReleaseMatch();
	}
	PumpPictures(ctx, kPicturesAFrame);
	if (g.landFormat == DXGI_FORMAT_UNKNOWN) return;
	g.landTaken.clear();
	const WorldTerrainLayout layout = WorldTerrainTake(g.landTaken, kLandStripsAFrame);
	if (layout.id != g.landLayout.id) {
		ReleaseLand();
		if (layout.id && layout.w > 0 && layout.h > 0) {
			g.landLayout = layout;
			g.waterTried = false;
			if (!MakeLand(ctx, layout)) NoLand(layout);
			else LogD("render", "world: land texture %d x %d at 1:%d", layout.w, layout.h, layout.scale);
		}
	}
	if (!g.land) return;
	if (layout.water != g.landLayout.water) {
		g.landLayout.water = layout.water;
		g.waterTried = false;
	}
	if (!g.waterTried) {
		g.waterTried = true;
		MakeWater(ctx, g.landLayout.water);
	}
	for (const WorldTerrainTile &t : g.landTaken) {
		if (t.layout != g.landLayout.id) continue;
		UploadStrip(ctx, t);
		g.landStrips++;
		g.landDirty = true;
	}
	g.landTaken.clear();
	if (!g.landDirty) return;
	LARGE_INTEGER now;
	QueryPerformanceCounter(&now);
	const bool all = g.landStrips >= g.landLayout.tiles;
	if (!all && static_cast<double>(now.QuadPart - g.landMipsAt) < kLandMipsEverySeconds * static_cast<double>(g_timing.freq)) return;
	ctx->GenerateMips(g.landSrv);
	if (g.waterDirty) ctx->GenerateMips(g.farWaterSrv);
	g.waterDirty = false;
	g.landMipsAt = now.QuadPart;
	g.landDirty = false;
	if (all && !g.landWhole) {
		g.landWhole = true;
		LogD("render", "world: the land's %d strips are on the card", g.landStrips);
	}
}

bool WorldGpuDraw(ID3D11Device *dev, ID3D11DeviceContext *ctx, const WorldGpuTarget &t, const WorldFrame &frame, const WorldShown &shown,
	const WorldCamSample &cam, const float *box)
{
	if (!t.rtv || t.bbW <= 0 || t.bbH <= 0 || !cam.on || cam.z <= 0 || !Ready(dev) || !WorldGpuFits(frame, t.fw, t.fh)) return false;
	LARGE_INTEGER start;
	QueryPerformanceCounter(&start);
	const bool play = shown.scene && frame.scene && shown.scene->epoch == frame.scene->epoch && shown.scene->fogEpoch == frame.scene->fogEpoch;
	const WorldScene *scene = play ? shown.scene.get() : frame.scene.get();
	const float back = play ? shown.back : 0;
	const bool tracking = cam.overview && scene && scene->tracking && scene->epoch == g.epoch;
	WorldGpuTarget ground = t;
	if (tracking) ground.brightness *= 0.73f;
	PrepareFrame(ctx, frame, scene);
	if (!g.landSrv || g.atlasFailed || !UpdateFog(ctx, frame)) return false;
	const bool crisp = cam.z * t.scale >= 0.999f;
	// If the mask cannot be bound, leave the game's own view untouched.
	if (frame.fogShaded) {
		FogConstants c = {};
		CameraConstant(c.cam, t, cam, crisp);
		memcpy(c.grid, g.fogGrid, sizeof(c.grid));
		c.mode[0] = frame.scene->explored->overview ? 1.0f : 0.0f;
		if (!SetConstants(ctx, g.fogCb, &c, sizeof(c))) return false;
	}

	D3D11_VIEWPORT vp = {0, 0, static_cast<float>(t.bbW), static_cast<float>(t.bbH), 0, 1};
	ctx->RSSetViewports(1, &vp);
	ctx->RSSetState(g.scissor);
	const D3D11_RECT view = {std::max(0L, static_cast<LONG>(std::floor(t.marginX + frame.map.left * t.scale))),
		std::max(0L, static_cast<LONG>(std::floor(t.marginY + frame.map.top * t.scale))),
		std::min(static_cast<LONG>(t.bbW), static_cast<LONG>(std::ceil(t.marginX + frame.map.right * t.scale))),
		std::min(static_cast<LONG>(t.bbH), static_cast<LONG>(std::ceil(t.marginY + frame.map.bottom * t.scale)))};
	// Sprites, foam and fog can extend beyond the terrain. Leave the cleared margins untouched.
	float cc[4];
	CameraConstant(cc, t, cam, crisp);
	const D3D11_RECT terrain = {std::lround(cam.bounds[0] * cc[0] + cc[1]), std::lround(cam.bounds[1] * cc[3] + cc[2]),
		std::lround(cam.bounds[2] * cc[0] + cc[1]), std::lround(cam.bounds[3] * cc[3] + cc[2])};
	D3D11_RECT scissor = {};
	IntersectRect(&scissor, &view, &terrain);
	ctx->RSSetScissorRects(1, &scissor);
	const bool shapes = scene && scene->epoch == g.epoch && DrawShapes(ctx, t, cam, crisp, back, g.armies, g.armyCount);
	ctx->OMSetRenderTargets(1, &t.rtv, nullptr);

	const bool useNear = cam.z >= kWorldNearFromZ;
	const auto drawNear = [&] { return DrawInstances(ctx, ground, cam, crisp, g.landInstances, g.landCount, false, 0, false, &frame.water); };
	// The camera can glide past the captured strips. Only a successful opaque draw over the live scissor replaces the far layer.
	const bool covered = useNear && cam.SameView(frame.camera) && g.nearCoverage.Covers(cc, scissor.left, scissor.top, scissor.right, scissor.bottom);
	if (!covered || !drawNear()) {
		const WorldTerrainLayout &l = g.landLayout;
		const float w = static_cast<float>(l.w) * l.scale, h = static_cast<float>(l.h) * l.scale;
		const auto ndcX = [&](float p) { return (p * cc[0] + cc[1]) * 2.0f / t.bbW - 1.0f; };
		const auto ndcY = [&](float p) { return 1.0f - (p * cc[3] + cc[2]) * 2.0f / t.bbH; };
		QuadConstants c = {{ndcX(l.x0), ndcY(l.y0), ndcX(l.x0 + w), ndcY(l.y0 + h)}, {0, 0, 1, 1},
			{static_cast<float>(l.w), static_cast<float>(l.h), 0, ground.brightness}, {}, {l.x0, l.y0, w, h}, {}};
		WaterConstant(c.water, frame.water);
		if (g.water) {
			c.flow[0] = 1.0f / (static_cast<float>(g.water->w) * g.water->scale);
			c.flow[1] = 1.0f / (static_cast<float>(g.water->h) * g.water->scale);
		}
		ID3D11ShaderResourceView *water[3] = {g.farWaterSrv, g.shallowSrv, g.deepSrv};
		ctx->PSSetShaderResources(1, 3, water);
		ctx->PSSetSamplers(1, 1, crisp ? &g.tiledPoint : &g.tiled);
		DrawQuad(ctx, c, g.landSrv, g.premultiplied);
		if (useNear) drawNear();
	}
	{
		DrawFoam(ctx, ground, cam, crisp, frame.water);
		// A scene of a match gone points at pictures that are no more.
		if (scene && scene->epoch == g.epoch) DrawInstances(ctx, t, cam, crisp, g.sprites, g.spriteCount, true, back, false, nullptr, tracking);
		if (frame.fogShaded) DrawFog(ctx);
		if (shapes) DrawArmies(ctx, t, cam, crisp, frame.fogShaded, scene->armyBounds, scissor, false);
		if (scene && scene->epoch == g.epoch && DrawShapes(ctx, t, cam, crisp, back, g.mules, g.muleCount)) {
			ctx->OMSetRenderTargets(1, &t.rtv, nullptr);
			DrawArmies(ctx, t, cam, crisp, frame.fogShaded, scene->muleBounds, scissor, true);
		}
		DrawRoutes(ctx, t, cam, frame.routes);
		if (scene && scene->epoch == g.epoch) DrawMarkers(ctx, t, cam, crisp, frame.fogShaded, scene->markers);
		DrawTimers(ctx, t, cam, frame.timers);
		if (scene && scene->epoch == g.epoch) DrawIcons(ctx, t, cam, scene->icons, back);
		if (frame.unitRoutes || !frame.orderClicks.points.empty()) DrawUnitRoutes(ctx, t, cam, frame);
		if (cam.overview && frame.showGroundRect) DrawGroundRect(ctx, t, cam, frame.groundRect);
		if (box) DrawBox(ctx, t, cam, crisp, box);
	}
	ID3D11ShaderResourceView *none[1 + kWorldAtlasArrays] = {};
	ctx->PSSetShaderResources(0, 1 + kWorldAtlasArrays, none);
	ctx->RSSetState(nullptr);
	ctx->OMSetBlendState(g.premultiplied, nullptr, 0xffffffffu);
	LARGE_INTEGER end;
	QueryPerformanceCounter(&end);
	NoteTiming(end.QuadPart - start.QuadPart);
	return true;
}
