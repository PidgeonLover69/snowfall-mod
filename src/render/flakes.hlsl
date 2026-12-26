// Falling flakes, drawn over every picture that is shown: three boxes around the camera, each flake's place from its number and
// the time, softened against the scene's distance, lit by the picture itself, under the game's interface.
// First written for LarpCity (GPL-3.0), changed for this mod.
cbuffer Frame : register(b0)
{
    float4 right, up, back;                 // w: scale across, scale up, -
    float4 was_right, was_up, was_back;     // the picture before
    float4 moved;                           // how the camera moved, w: seconds since
    float4 size;                            // of the picture shown, and one over it
    float4 render;                          // size of the kept distances, xy; offset of this frame's grid in pixels, zw
    float4 place;                           // the camera, w: turn of the clock
    float4 map_scale, map_offset;           // the roofs seen from above; w: there are any; turn of the clock before
    float4 look;                            // least and most width, slowest and fastest
    float4 more;                            // seconds since, gain, how fast the light follows near and far
    float4 layer[3];                        // box, -, wind; layer[1].y: interface known, layer[2].y: 1 linear
    float4 start[3];
};
cbuffer Draw : register(b1) { uint which; };
Texture2D<float4> picture : register(t0);
Texture2D<float> distances : register(t1);
Texture2D<float> roofs : register(t2);
Texture2D<float4> over_white : register(t3);
Texture2D<float4> over_black : register(t4);
StructuredBuffer<float4> light_in : register(t5);
RWStructuredBuffer<float4> light_out : register(u0);
SamplerState stretch : register(s0);

static const float TURN = 6.2831853, PERIOD = 512.0;
static const uint CELLS_X = 16, CELLS_Y = 9, CELLS = CELLS_X * CELLS_Y, SKY_CELLS = 48, ROOFS_KEPT = 1024;
static const float PIXELS_LEAST = 0.75, SMALL_FADES = 1.3, SHUTTER = 0.15, STREAK_MOST = 60.0, NEAR_GONE = 0.35, NEAR_WHOLE = 1.3, LOCAL_LIGHT = 0.3;
static const float ROOF_ABOVE = 0.3, ROOF_EDGE = 0.8, TREE_ROUGH = 1.0, TREE_LETS_THROUGH = 0.35, ROOF_WHOLE = 0.55, TREE_SURE = 2.5;
static const float BRIGHTEST = 0.92, SKY_SHARE = 0.5, LIGHTER = 0.045, WHITEST = 0.97;

bool is_linear() { return layer[2].y > 0.5; }
float3 linear_of(float3 c) { return is_linear() ? c : pow(saturate(c), 2.2); }
float3 shown(float3 c) { return is_linear() ? c : pow(min(c, BRIGHTEST), 1.0 / 2.2); }
float3 sound(float3 c) { return float3(c.x > 0.0 && c.x < 60000.0 ? c.x : 0.0, c.y > 0.0 && c.y < 60000.0 ? c.y : 0.0, c.z > 0.0 && c.z < 60000.0 ? c.z : 0.0); }

groupshared float3 cells[CELLS];
[numthreads(16, 9, 1)]
void gather(uint3 id : SV_DispatchThreadID, uint at : SV_GroupIndex)
{
    float3 sum = 0.0;
    const float2 cell = size.xy / float2(CELLS_X, CELLS_Y);
    [loop] for (uint k = 0; k < 32; ++k)
    {
        const float2 spot = frac(float2(0.5, 0.5) + float(k) * float2(0.7548777, 0.5698403));
        sum += sqrt(sound(linear_of(picture.Load(int3((float2(id.xy) + spot) * cell, 0)).rgb)));
    }
    sum /= 32.0, sum *= sum;
    cells[at] = sum;
    GroupMemoryBarrierWithGroupSync();
    light_out[at] = float4(lerp(sound(light_out[at].rgb), sum, more.z), 1.0);
    if (at == 0)
    {
        float3 all_of_it = 0.0, sky = 0.0;
        [loop] for (uint c = 0; c < CELLS; ++c) { all_of_it += sqrt(cells[c]); if (c < SKY_CELLS) sky += sqrt(cells[c]); }
        all_of_it /= float(CELLS), sky /= float(SKY_CELLS);
        light_out[CELLS] = float4(lerp(sound(light_out[CELLS].rgb), max(all_of_it * all_of_it, sky * sky * SKY_SHARE), more.w), 1.0);
    }
}
float3 light_at(float2 share)
{
    const float2 at = saturate(share) * float2(CELLS_X, CELLS_Y) - 0.5, low = floor(at), f = at - low;
    const uint2 a = uint2(clamp(low, 0.0, float2(CELLS_X - 1, CELLS_Y - 1))), b = uint2(clamp(low + 1.0, 0.0, float2(CELLS_X - 1, CELLS_Y - 1)));
    const float3 near_light = lerp(lerp(light_in[a.y * CELLS_X + a.x].rgb, light_in[a.y * CELLS_X + b.x].rgb, f.x), lerp(light_in[b.y * CELLS_X + a.x].rgb, light_in[b.y * CELLS_X + b.x].rgb, f.x), f.y);
    const float3 c = lerp(light_in[CELLS].rgb, near_light, LOCAL_LIGHT);
    return lerp(c, dot(c, float3(0.2126, 0.7152, 0.0722)) * float3(0.97, 1.0, 1.05), 0.6) * more.y;
}

uint scrambled(uint h) { h = (h ^ (h >> 16)) * 0x45d9f3bu; h = (h ^ (h >> 16)) * 0x45d9f3bu; return h ^ (h >> 16); }
float4 shares(uint seed)
{
    const uint a = scrambled(seed), b = scrambled(a + 0x9e3779b9u), c = scrambled(b + 0x9e3779b9u), d = scrambled(c + 0x9e3779b9u);
    return float4(a >> 8, b >> 8, c >> 8, d >> 8) / 16777216.0;
}
float3 swirl(float4 h, float turn)
{
    const float2 cycles = floor(lerp(60.0, 190.0, h.xy)), wide = lerp(0.04, 0.2, h.zw);
    const float a = TURN * frac(cycles.x * turn + h.z), b = TURN * frac(cycles.y * turn + h.w);
    return float3(wide.x * sin(a) + 0.4 * wide.y * cos(b), wide.x * cos(a) - 0.4 * wide.y * sin(b), 0.25 * wide.y * sin(b));
}
bool sheltered(float3 world, float4 h)
{
    if (map_scale.w <= 0.0) return false;
    const float2 used = float2(roofs.Load(int3(0, ROOFS_KEPT, 0)), roofs.Load(int3(1, ROOFS_KEPT, 0)));
    const float2 middle = world.xy + (h.xy - 0.5) * ROOF_EDGE;
    float covered = 0.0, least = 100000.0, most = -100000.0;
    [unroll] for (int k = 0; k < 5; ++k)
    {
        static const float2 spots[5] = { float2(0.0, 0.0), float2(0.3, 0.0), float2(-0.3, 0.0), float2(0.0, 0.3), float2(0.0, -0.3) };
        const float2 uv = (middle + spots[k]) * map_scale.xy + map_offset.xy;
        if (any(uv <= 0.0) || any(uv >= 1.0)) return false;
        const float seen = roofs.Load(int3(uv * used, 0));
        if (map_scale.z > 0.0 ? seen <= 0.00001 : seen >= 0.99999) continue;   // the far end of the picture: it saw nothing there
        const float top = (seen - map_offset.z) / map_scale.z;
        if (top > world.z + ROOF_ABOVE) covered += 0.2, least = min(least, top), most = max(most, top);
    }
    if (covered > ROOF_WHOLE && most - least < TREE_SURE) return true;
    return h.z < (most - least > TREE_ROUGH ? covered * (1.0 - TREE_LETS_THROUGH) : covered);
}

float3 picture_at(float2 pixel) { return sound(picture.Load(int3(clamp(int2(pixel), int2(0, 0), int2(size.xy) - 1), 0)).rgb); }
float3 behind(float2 at, float2 along, float2 reach)
{
    const float2 far = along * reach.x, side = float2(-along.y, along.x) * reach.y;
    const float3 middle = picture_at(at), around = picture_at(at + far) + picture_at(at - far) + picture_at(at + side) + picture_at(at - side);
    return max(middle, (middle + around) / 5.0);
}
float3 against(float3 lit, float3 scene)   // before a white wall a flake is a little lighter than the wall
{
    const float3 seen = is_linear() ? pow(saturate(scene), 1.0 / 2.2) : scene;
    const float bright = smoothstep(0.35, 0.7, dot(seen, float3(0.2126, 0.7152, 0.0722)));
    const float3 lighter = min(seen + LIGHTER * more.y * bright, max(seen, WHITEST));
    return is_linear() ? max(lit, max(scene, pow(lighter, 2.2))) : max(lit, lighter);
}

struct Flake
{
    float4 position : SV_Position;
    float2 at : TEXCOORD0;
    nointerpolation float4 body : TEXCOORD1;
    nointerpolation float4 light : TEXCOORD2;
};
float2 pixel_of(float3 v, float sx, float sy) { return (float2(v.x * sx, -v.y * sy) / -v.z * 0.5 + 0.5) * size.xy; }

Flake flake(uint vertex : SV_VertexID, uint instance : SV_InstanceID)
{
    Flake o;
    o.position = float4(-2.0, -2.0, 0.0, 1.0), o.at = 0.0, o.body = 0.0, o.light = 0.0;
    const float box = layer[which].x;
    const uint seed = instance * 4u + which * 0x01000193u;
    const float4 h = shares(seed), s = shares(seed + 1u);
    const float cycles = max(1.0, round(lerp(look.z, look.w, h.w) * PERIOD / box));
    const float3 p = frac(h.xyz - start[which].xyz - float3(0.0, 0.0, frac(cycles * place.w))), now = swirl(s, place.w);
    const float3 rel = (p - 0.5) * box + now, off = abs(p - 0.5) * 2.0;
    float whole = saturate((1.0 - max(off.x, max(off.y, off.z))) * 6.0);
    const float3 v = float3(dot(rel, right.xyz), dot(rel, up.xyz), dot(rel, back.xyz));
    const float metres = -v.z;
    whole *= saturate((metres - NEAR_GONE) / (NEAR_WHOLE - NEAR_GONE));
    if (whole <= 0.0) return o;
    const float2 at = pixel_of(v, right.w, up.w);
    const float seen = 0.5 * lerp(look.x, look.y, s.w * s.w) * 0.5 * size.y * up.w / metres, radius = max(seen, PIXELS_LEAST);
    if (any(at < -radius - STREAK_MOST) || any(at > size.xy + radius + STREAK_MOST)) return o;
    if (sheltered(place.xyz + rel, shares(seed + 2u))) return o;

    const float falls = cycles * box / PERIOD * moved.w;
    const float3 before = rel + moved.xyz + float3(-more.x * layer[which].z, -more.x * layer[which].w, falls) + swirl(s, map_offset.w) - now;
    const float3 w = float3(dot(before, was_right.xyz), dot(before, was_up.xyz), dot(before, was_back.xyz));
    const float2 streak = (-w.z > 0.1 ? pixel_of(w, was_right.w, was_up.w) - at : 0.0) * SHUTTER;
    float run = length(streak);
    const float2 along = run > 0.5 ? streak / run : float2(1.0, 0.0);
    run = min(run, STREAK_MOST);
    const float half_run = run > 0.5 ? 0.5 * run : 0.0;
    const float2 spread = float2(vertex & 1u ? 1.0 : -1.0, vertex & 2u ? 1.0 : -1.0) * float2(half_run + radius + 0.5, radius + 0.5);
    const float2 px = at + along * spread.x + float2(-along.y, along.x) * spread.y;
    o.position = float4(px * size.zw * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.5, 1.0);
    o.at = spread;
    o.body = float4(radius, half_run, metres, TURN * s.x);
    o.light = float4(against(shown(light_at(at * size.zw)), behind(at, along, float2(half_run + 0.5 * radius, 0.5 * radius))), whole * pow(min(seen / radius, 1.0), SMALL_FADES) * radius / (radius + half_run));
    return o;
}
float interface_at(float2 pixel)   // how much of the picture is covered by the game's interface here
{
    if (layer[1].y <= 0.5) return 0.0;
    const float3 let = over_white.SampleLevel(stretch, pixel * size.zw, 0).rgb - over_black.SampleLevel(stretch, pixel * size.zw, 0).rgb;
    return saturate(1.0 - max(let.r, max(let.g, let.b)));
}
float4 paint(Flake i) : SV_Target0
{
    const float2 q = float2(max(abs(i.at.x) - i.body.y, 0.0), i.at.y);
    float d = length(q) / i.body.x;
    const float lumpy = saturate(i.body.x * 0.2 - 0.6), angle = atan2(q.y, i.at.x + 0.0001) + i.body.w;
    d *= 1.0 + lumpy * (0.12 * sin(angle * 2.0) + 0.09 * sin(angle * 3.0 + i.body.w * 2.0) + 0.05 * sin(angle * 5.0 + i.body.w * 3.0));
    float shape = saturate(1.0 - d * d);
    shape *= shape * (1.0 - 0.35 * lumpy);
    const int2 texel = clamp(int2(i.position.xy * size.zw * render.xy + render.zw), int2(0, 0), int2(render.xy) - 1);
    const float clear = saturate((distances.Load(int3(texel, 0)) - i.body.z) / (0.04 + 0.01 * i.body.z));
    const float alpha = shape * i.light.w * clear * (1.0 - interface_at(i.position.xy));
    if (alpha <= 0.003) discard;
    return float4(i.light.rgb * alpha, alpha);
}
