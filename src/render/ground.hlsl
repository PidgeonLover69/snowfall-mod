// Snow that lies: colour, smoothness, reflectance and normal of the surface under every pixel, laid over what is there.
// Runs in place of the full-screen snow draw the game has but never asks for, with everything that draw has bound.
// First written for LarpCity (GPL-3.0), changed for this mod.

// ---- what is bound: twelve words from the PC layer, its lists of heap places, two samplers ----
cbuffer Words : register(b0, space0) { uint4 words[3]; };
#ifdef BOUND   // some layers bind each picture and block of this draw by itself instead
ByteAddressBuffer bound_screen : register(t128, space1);
cbuffer BoundSnow : register(b129, space1) { float4 bound_snow[9]; };
cbuffer BoundCamera : register(b131, space1) { float4 bound_camera[30]; };
Texture2D<float4> bound_noises : register(t3, space2);
Texture2D<uint4> bound_stencils : register(t4, space2);
Texture2D<float4> bound_depths : register(t7, space2);
Texture2D<float4> bound_normals : register(t9, space2);
Texture2D<float4> bound_roofs : register(t11, space2);
Texture2D<float4> bound_colours : register(t12, space2);
Texture2D<float4> bound_bumps : register(t13, space2);
#else
ByteAddressBuffer places : register(t252, space1);
#endif
SamplerState across_noise : register(s3, space0);
SamplerState across_snow : register(s4, space0);

// Entries of the draw's two tables, in descriptors.
static const uint FIRST_STENCIL = 7, FIRST_DEPTH = 11, FIRST_NORMAL = 14;
static const uint SECOND_SCREEN = 1, SECOND_ROOFS = 2, SECOND_COLOUR = 3, SECOND_BUMP = 4, SECOND_NOISE = 6, SECOND_CAMERA = 7, SECOND_SNOW = 8;
static const uint CAMERA_PLACE = 192, CAMERA_VIEW = 352, SCREEN_ROW = 64, SNOW_ROWS = 64;
static const uint LIST_PLACES = (1u << 17) + (1u << 18);
static const float HEAP_SCALE = 4194304.0f;   // the size of the heap comes in as the depth of the triangle

uint heap_size(float4 position) { return uint(position.z * HEAP_SCALE + 0.5f); }
#ifdef BOUND
#define PICTURE(bound, start, entry, size) bound
uint word_of(uint start, uint entry) { return entry; }
float4 row_of(uint word, uint at, uint size)
{
    if (word == SECOND_SCREEN) return float4(asfloat(bound_screen.Load3(at)), 0.0f);
    return word == SECOND_CAMERA ? bound_camera[min(at >> 4u, 29u)] : bound_snow[min(at >> 4u, 8u)];
}
#else
#define PICTURE(bound, start, entry, size) ResourceDescriptorHeap[place_of(start, entry, size)]
uint word_of(uint start, uint entry) { return places.Load(((start >> 5u) + entry) << 2u); }
uint place_of(uint start, uint entry, uint size) { return min(word_of(start, entry), size - 1u); }
float4 row_of(uint word, uint at, uint size)   // a constant block is a view of its own or a stretch of one view of everything
{
    bool stretch = (word & 0x80000000u) != 0u;
    ByteAddressBuffer block = ResourceDescriptorHeap[stretch ? size - 1u - LIST_PLACES : min(word, size - 1u)];
    return asfloat(block.Load4(min((stretch ? word << 4u : 0u) + at, 0x7FFFFFC0u)));
}
#endif

// ---- how the snow lies ----
static const float SLOPE_NONE = 0.30f, SLOPE_FULL = 0.65f, SLOPE_NONE_THIN = 0.80f, SLOPE_FULL_THIN = 0.95f, SLOPE_FROM_SMOOTH = 0.6f;
static const float SLOPE_NONE_LEAVES = 0.12f, SLOPE_FULL_LEAVES = 0.48f, LEAVES_LEAST = 0.1f;
static const float SNOW_TILES_PER_METRE = 0.25f, CRYSTAL_NORMAL = 0.30f, GROUND_NORMAL_KEPT = 0.15f;
static const float MAP_BORDER = 0.04f, MAP_STEP = 0.13f, ROOF_ROUGH = 0.10f, LEAVES_ROUGH = 0.30f, LEAVES_THIN = 0.15f;
static const float DRIFT_PER_HEIGHT = 0.24f, DRIFT_LEAST = 0.35f, DRIFT_MOST = 3.0f, DRIFT_NOISE_PERIOD = 1.7f, DRIFT_NOISE = 0.5f, DRIFT_BARE = 0.97f;
static const float NOISE_LOW = 0.30f, NOISE_SPAN = 0.55f;
static const float SMOOTH_RADIUS = 0.22f, SMOOTH_PIXELS_LEAST = 1.5f, SMOOTH_PIXELS_MOST = 40.0f, SMOOTH_PLANE = 0.12f;
static const uint OCTAVES = 4u;
static const float PERIOD[OCTAVES] = { 3.1f, 1.13f, 0.37f, 0.11f };
static const float HEIGHT[OCTAVES] = { 0.13f, 0.085f, 0.034f, 0.0075f };
static const float PIXELS_PER_PERIOD = 4.0f, PATCH_NONE = 0.84f, PATCH_ALL = 0.04f, PATCH_EDGE = 0.06f, BARE_PULL = 1.1f;
static const float THIN_PERIOD[3] = { 0.90f, 0.32f, 0.10f };
static const float THIN_SHARE[3] = { 0.45f, 0.35f, 0.20f };
static const float THIN_CONTRAST = 1.9f, THIN_REACH = 1.4f, RIM_HEIGHT = 0.05f, COVER_THIN = 0.80f;
static const float3 SNOW_CREST = float3(0.74f, 0.77f, 0.81f), SNOW_HOLLOW = float3(0.47f, 0.55f, 0.68f);
static const float SNOW_TEXTURE = 0.30f, CLUMP_PERIOD = 0.42f, CLUMP_HEIGHT = 0.05f, CLUMP_GAP_LOW = 0.18f, CLUMP_GAP_HIGH = 0.42f, CLUMP_GAP_COVER = 0.25f, BLADE_SIDE = 0.45f;
static const uint VEHICLE = 2u, VEGETATION = 3u;   // kinds of surface in the lowest three bits of the stencil

struct Output
{
    float4 colour : SV_Target0;
    float4 smoothness : SV_Target1;
    float4 reflectance : SV_Target2;
    float4 normal : SV_Target3;
};

// ---- camera ----
struct Camera
{
    float3 x, y, z, w;   // what a place beside the camera is multiplied with, for each number of its place on the screen
    float near;
    float3 place;
};
Camera camera_of(uint start, uint size)
{
    uint word = word_of(start, SECOND_CAMERA);
    float4 a = row_of(word, CAMERA_VIEW, size), b = row_of(word, CAMERA_VIEW + 16u, size), c = row_of(word, CAMERA_VIEW + 32u, size), d = row_of(word, CAMERA_VIEW + 48u, size);
    Camera o;
    o.x = float3(a.x, b.x, c.x), o.y = float3(a.y, b.y, c.y), o.z = float3(a.z, b.z, c.z), o.w = float3(a.w, b.w, c.w);
    o.near = d.z;
    o.place = row_of(word, CAMERA_PLACE, size).xyz;
    return o;
}
struct Rays { float3 at, step_x, step_y; };   // to the point one metre ahead that a pixel shows, and how it moves from pixel to pixel
Rays rays_of(Camera c, float2 pixel, float2 screen)
{
    float3 along_x = cross(c.y, c.w), along_y = cross(c.w, c.x), ahead = cross(c.x, c.y);
    float volume = dot(c.x, along_x);
    along_x /= volume, along_y /= volume, ahead /= volume;
    float2 on = float2(pixel.x / screen.x * 2.0f - 1.0f, 1.0f - pixel.y / screen.y * 2.0f);
    Rays r;
    r.at = along_x * on.x + along_y * on.y + ahead;
    r.step_x = along_x * (2.0f / screen.x), r.step_y = along_y * (-2.0f / screen.y);
    return r;
}
float metres_of(Camera c, float3 ray, float raw)
{
    float over = raw - dot(ray, c.z);
    return c.near / (abs(over) > 1e-12f ? over : 1e-12f);
}
float3 normal_of(float3 stored)   // two numbers of twelve bits in three bytes: a point on an octahedron laid flat
{
    uint3 bytes = uint3(round(stored * 255.0f));
    float2 flat_at = float2(bytes.x + ((bytes.y & 15u) << 8u), (bytes.y >> 4u) + (bytes.z << 4u)) / 2047.5f - 1.0f;
    float3 n = float3(flat_at, 1.0f - abs(flat_at.x) - abs(flat_at.y));
    if (n.z < 0.0f) n.xy = (1.0f - abs(n.yx)) * float2(n.x < 0.0f ? -1.0f : 1.0f, n.y < 0.0f ? -1.0f : 1.0f);
    return normalize(n);
}

// ---- soft hills from numbers alone ----
uint scrambled(int2 cell)
{
    uint h = uint(cell.x) * 0x8da6b343u + uint(cell.y) * 0xd8163841u;
    h = (h ^ (h >> 15u)) * 0x2c1b3c6du;
    h = (h ^ (h >> 12u)) * 0x297a2d39u;
    return h ^ (h >> 15u);
}
float corner(int2 cell) { return float(scrambled(cell) >> 8u) / 16777215.0f; }
float3 hills(float2 at)   // height, and how it rises to both sides
{
    float2 whole = floor(at), f = at - whole;
    int2 cell = int2(whole);
    float2 u = f * f * f * (f * (f * 6.0f - 15.0f) + 10.0f), du = 30.0f * f * f * (f * (f - 2.0f) + 1.0f);
    float a = corner(cell), b = corner(cell + int2(1, 0)), c = corner(cell + int2(0, 1)), d = corner(cell + int2(1, 1));
    float k = a - b - c + d;
    return float3(a + (b - a) * u.x + (c - a) * u.y + k * u.x * u.y, du * (float2(b - a, c - a) + k * u.yx));
}

// ---- roofs and trees above, from the picture the game draws from high up while something falls ----
struct Above { float4 scale, offset, rule; };   // scale.w: there is a picture; offset.w: the amount of snow; rule: from which height, how fast, and two sizes of the speckle
float top_of(float seen, Above a)   // the height of what lies highest. The picture ends some way below the camera: at its far end it saw nothing, and that is no roof
{
    bool nothing = a.scale.z > 0.0f ? seen <= 0.00001f : seen >= 0.99999f;
    return nothing ? -100000.0f : (seen - a.offset.z) / a.scale.z;
}
float roof_share(Texture2D<float4> roofs, float2 at, float2 stride, int2 last, Above a, float ground, float reach)
{
    static const float2 disc[20] = {
        float2(0.20f, 0.00f), float2(-0.13f, 0.21f), float2(-0.06f, -0.32f), float2(0.27f, 0.28f), float2(-0.44f, -0.08f),
        float2(0.35f, -0.35f), float2(0.02f, 0.55f), float2(-0.42f, -0.42f), float2(0.63f, 0.05f), float2(-0.45f, 0.48f),
        float2(0.05f, -0.69f), float2(0.44f, 0.57f), float2(-0.74f, -0.16f), float2(0.65f, -0.40f), float2(-0.19f, 0.78f),
        float2(-0.42f, -0.71f), float2(0.84f, 0.20f), float2(-0.80f, 0.36f), float2(0.38f, -0.82f), float2(0.24f, 0.90f)
    };
    float share = 0.0f;
    [unroll] for (uint k = 0u; k < 20u; ++k)
    {
        int2 texel = clamp(int2(at + disc[k] * reach * stride), int2(0, 0), last);
        float top = top_of(roofs.Load(int3(texel, 0)).x, a) - ground;
        share += saturate((top - a.rule.x) * a.rule.y);
    }
    return share / 20.0f;
}
float open_to_sky(Texture2D<float4> roofs, Above a, float3 world)
{
    float2 uv = world.xy * a.scale.xy + a.offset.xy;
    float2 inside = min(uv, 1.0f - uv);
    if (a.scale.w <= 0.0f || a.rule.y <= 0.0f || min(inside.x, inside.y) <= 0.0f) return 1.0f;
    uint width, height;
    roofs.GetDimensions(width, height);
    float2 at = uv * float2(width, height), per_metre = abs(a.scale.xy) * float2(width, height);
    float2 stride = max(1.0f, MAP_STEP * per_metre);
    float cover[25], top[25];
    float covered = 0.0f, mean = 0.0f;
    float2 lean = 0.0f, spread = 0.0001f;
    [unroll] for (int k = 0; k < 25; ++k)
    {
        float2 step = float2(k % 5 - 2, k / 5 - 2);
        int2 texel = clamp(int2(at + step * stride), int2(0, 0), int2(width, height) - 1);
        top[k] = top_of(roofs.Load(int3(texel, 0)).x, a) - world.z;
        cover[k] = saturate((top[k] - a.rule.x) * a.rule.y);
        covered += cover[k], mean += cover[k] * top[k];
    }
    mean /= max(covered, 0.0001f);
    [unroll] for (int m = 0; m < 25; ++m)
    {
        float2 step = float2(m % 5 - 2, m / 5 - 2);
        lean += cover[m] * (top[m] - mean) * step, spread += cover[m] * step * step;
    }
    lean /= spread;
    float rough = 0.0f;
    [unroll] for (int j = 0; j < 25; ++j) rough += cover[j] * abs(top[j] - mean - dot(lean, float2(j % 5 - 2, j / 5 - 2)));
    float leaves = smoothstep(ROOF_ROUGH, LEAVES_ROUGH, rough / max(covered, 0.0001f));   // a crown is rough from point to point, a roof is not
    float border = saturate(min(inside.x, inside.y) / MAP_BORDER), under = 0.0f;
    [branch] if (covered > 0.0f)
    {
        float reach = clamp(DRIFT_PER_HEIGHT * mean, DRIFT_LEAST, DRIFT_MOST);
        float2 bent = hills(world.xy / DRIFT_NOISE_PERIOD).yz * DRIFT_NOISE * min(1.0f, reach / DRIFT_NOISE_PERIOD);
        float share = roof_share(roofs, at + bent * per_metre, per_metre, int2(width, height) - 1, a, world.z, reach);
        under = saturate((share - 0.5f) / (DRIFT_BARE - 0.5f));
    }
    return 1.0f - lerp(under * border, covered * border / 25.0f * LEAVES_THIN, leaves);
}

// ---- the snow's own shape ----
struct Layer { float level; float2 level_slope, slope; };
Layer snow_layer(float2 world, float footprint)
{
    Layer l = (Layer)0;
    float total = 0.0f;
    [unroll] for (uint i = 0u; i < OCTAVES; ++i)
    {
        bool turn = (i & 1u) != 0u;
        float2 turned = turn ? float2(world.x * 0.8f - world.y * 0.6f, world.x * 0.6f + world.y * 0.8f) : world;
        float3 h = hills(turned / PERIOD[i] + float(i) * 17.3f);
        float2 g = (turn ? float2(h.y * 0.8f + h.z * 0.6f, h.z * 0.8f - h.y * 0.6f) : h.yz) / PERIOD[i];
        float seen = saturate(2.0f - footprint * PIXELS_PER_PERIOD / PERIOD[i]);
        l.level += HEIGHT[i] * lerp(0.5f, h.x, seen);
        l.slope += HEIGHT[i] * g * seen;
        total += HEIGHT[i];
    }
    l.level /= total, l.level_slope = l.slope / total;
    return l;
}
float thinned(float2 world, float footprint, float sky)
{
    float n = 0.0f;
    [unroll] for (uint i = 0u; i < 3u; ++i)
    {
        float seen = saturate(2.0f - footprint * PIXELS_PER_PERIOD / THIN_PERIOD[i]);
        n += THIN_SHARE[i] * lerp(0.5f, hills(world / THIN_PERIOD[i] + float(i) * 7.3f).x, seen);
    }
    n = saturate((n - 0.5f) * THIN_CONTRAST + 0.5f);
    return smoothstep(0.0f, 1.0f, saturate((sky * THIN_REACH - n) / (THIN_REACH - 1.0f)));
}
float3 smooth_normal(Texture2D<float4> normals, Texture2D<float4> depths, Texture2D<uint4> stencils, int2 texel, int2 last, Camera c, Rays r, float metres, float3 n, uint kind, float pixels)
{
    static const float2 ring[12] = {
        float2(1.0f, 0.0f), float2(0.5f, 0.866f), float2(-0.5f, 0.866f), float2(-1.0f, 0.0f), float2(-0.5f, -0.866f), float2(0.5f, -0.866f),
        float2(0.43f, 0.25f), float2(0.0f, 0.5f), float2(-0.43f, 0.25f), float2(-0.43f, -0.25f), float2(0.0f, -0.5f), float2(0.43f, -0.25f)
    };
    float3 here = r.at * metres, sum = n;
    [loop] for (uint k = 0u; k < 12u; ++k)
    {
        int2 at = clamp(texel + int2(round(ring[k] * pixels)), int2(0, 0), last);
        float2 moved = float2(at - texel);
        float3 ray = r.at + r.step_x * moved.x + r.step_y * moved.y;
        float there_metres = metres_of(c, ray, depths.Load(int3(at, 0)).x);
        float3 m = normal_of(normals.Load(int3(at, 0)).yzw);
        bool same = (stencils.Load(int3(at, 0)).y & 7u) == kind && abs(there_metres - metres) < 0.05f * metres + 0.3f;
        float off = abs(dot(ray * there_metres - here, kind == VEGETATION ? float3(0.0f, 0.0f, 1.0f) : n));
        sum += m * (same ? saturate(2.0f - off / SMOOTH_PLANE) : 0.0f);
    }
    return dot(sum, sum) > 0.0001f ? normalize(sum) : n;
}

float4 whole(uint vertex : SV_VertexID) : SV_Position { return float4(vertex == 1u ? 3.0f : -1.0f, vertex == 2u ? -3.0f : 1.0f, 0.0f, 1.0f); }

Output lie(float4 position : SV_Position)
{
    const uint size = heap_size(position), first = words[2].x, second = words[2].y;
    Texture2D<float4> depths = PICTURE(bound_depths, first, FIRST_DEPTH, size);
    Texture2D<uint4> stencils = PICTURE(bound_stencils, first, FIRST_STENCIL, size);
    Texture2D<float4> normals = PICTURE(bound_normals, first, FIRST_NORMAL, size);
    Texture2D<float4> roofs = PICTURE(bound_roofs, second, SECOND_ROOFS, size);
    Texture2D<float4> colours = PICTURE(bound_colours, second, SECOND_COLOUR, size);
    Texture2D<float4> bumps = PICTURE(bound_bumps, second, SECOND_BUMP, size);
    Texture2D<float4> noises = PICTURE(bound_noises, second, SECOND_NOISE, size);
    uint width, height;
    depths.GetDimensions(width, height);
    const int2 texel = int2(position.xy), last = int2(width, height) - 1;
    const uint snow_word = word_of(second, SECOND_SNOW);
    Above above;
    above.scale = row_of(snow_word, SNOW_ROWS, size), above.offset = row_of(snow_word, SNOW_ROWS + 16u, size), above.rule = row_of(snow_word, SNOW_ROWS + 32u, size);
    const float amount = saturate(above.offset.w);
    const float2 screen = row_of(word_of(second, SECOND_SCREEN), SCREEN_ROW, size).yz;

    const float raw = depths.Load(int3(texel, 0)).x;
    const uint stencil = stencils.Load(int3(texel, 0)).y, kind = stencil & 7u;
    const float3 n = normal_of(normals.Load(int3(texel, 0)).yzw);
    const Camera camera = camera_of(second, size);
    const Rays rays = rays_of(camera, position.xy, screen);
    const float metres = metres_of(camera, rays.at, raw);
    const float footprint = max(length(rays.step_x), length(rays.step_y)) * abs(metres);
    const float3 place = rays.at * metres - camera.place;
    const float2 world = place.xy;
    const bool vegetation = kind == VEGETATION;

    const float sky = open_to_sky(roofs, above, place);
    const float2 tiled = world * SNOW_TILES_PER_METRE, dx = ddx(tiled), dy = ddy(tiled);
    const float4 colour = colours.SampleGrad(across_snow, tiled, dx, dy);
    const float2 bump = bumps.SampleGrad(across_snow, tiled, dx, dy).xy * 2.0f - 1.0f;
    const float speckle = 0.5f * (noises.SampleLevel(across_noise, world * above.rule.z, 0.0f).x + noises.SampleLevel(across_noise, world * -above.rule.w, 0.0f).x);
    const float grain = saturate((speckle - NOISE_LOW) / NOISE_SPAN);
    const float across = max(0.0001f, sqrt(footprint * max(footprint, min(0.5f, max(length(ddx(world)), length(ddy(world)))))));
    const Layer layer = snow_layer(world, across);
    const bool skipped = raw >= 1.0f || metres <= 0.0f || metres > 20000.0f || (stencil & 3u) == 1u || kind == VEHICLE;
    float3 soft = n;
    if (!skipped && (vegetation || n.z > 0.05f))
        soft = smooth_normal(normals, depths, stencils, texel, last, camera, rays, metres, n, kind, clamp(SMOOTH_RADIUS / max(footprint, 0.00001f), SMOOTH_PIXELS_LEAST, SMOOTH_PIXELS_MOST));
    const float up = lerp(n.z, soft.z, vegetation ? 1.0f : SLOPE_FROM_SMOOTH);
    const float2 rule = vegetation ? float2(SLOPE_NONE_LEAVES, SLOPE_FULL_LEAVES) : float2(SLOPE_NONE, SLOPE_FULL);
    const float slope = smoothstep(lerp(SLOPE_NONE_THIN, rule.x, amount), lerp(SLOPE_FULL_THIN, rule.y, amount), up);
    const float edge = lerp(PATCH_NONE, PATCH_ALL, amount);
    const float level = 0.8f * layer.level + 0.2f * grain - BARE_PULL * (1.0f - slope);
    const float drifted = sky < 1.0f ? thinned(world, across, sky) : 1.0f;
    const float lying = slope > 0.0f ? smoothstep(edge - PATCH_EDGE, edge + PATCH_EDGE, level) * drifted : 0.0f;
    if (skipped || lying <= (vegetation ? LEAVES_LEAST : 0.0f)) discard;

    float weight = lying * lerp(COVER_THIN, 1.0f, amount);
    const float3 base = normalize(soft + (n - soft) * GROUND_NORMAL_KEPT);
    float2 lean = layer.slope + bump * CRYSTAL_NORMAL * saturate(2.0f - across * 40.0f) + layer.level_slope * RIM_HEIGHT * 4.0f * lying * (1.0f - lying) / PATCH_EDGE;
    float crest = saturate(layer.level * 2.2f - 0.6f);
    if (vegetation)   // clumps, and gaps between the blades
    {
        const float3 clump = hills(world / CLUMP_PERIOD + place.z * 0.7f);
        const float seen = saturate(2.0f - across * PIXELS_PER_PERIOD / CLUMP_PERIOD);
        const float filled = smoothstep(CLUMP_GAP_LOW, CLUMP_GAP_HIGH, clump.x + 0.3f * (layer.level - 0.5f));
        const float side = saturate((dot(n, soft) - BLADE_SIDE) / (1.0f - BLADE_SIDE));
        weight *= lerp(0.8f, lerp(lerp(CLUMP_GAP_COVER, 1.0f, side) * CLUMP_GAP_COVER, 1.0f, filled), seen);
        lean += clump.yz * CLUMP_HEIGHT / CLUMP_PERIOD * seen;
        crest = saturate(lerp(crest, clump.x, 0.6f * seen));
    }
    const float tone = lerp(1.0f, dot(colour.xyz, 1.0f / 3.0f), SNOW_TEXTURE);
    const float3 lifted = normalize(float3(base.xy - lean * base.z, base.z));
    Output o;
    o.colour = float4(lerp(SNOW_HOLLOW, SNOW_CREST, crest) * tone, weight);
    o.smoothness = float4(1.0f - colour.w, 0.0f, 0.0f, weight);
    o.reflectance = float4(0.0f, 0.0f, 0.0f, weight);
    o.normal = float4(lifted * 0.5f + 0.5f, weight);
    return o;
}

// ---- kept for the falling flakes ----
float distance_kept(float4 position : SV_Position) : SV_Target0
{
    const uint size = heap_size(position), second = words[2].y;
    Texture2D<float4> depths = PICTURE(bound_depths, words[2].x, FIRST_DEPTH, size);
    const float2 screen = row_of(word_of(second, SECOND_SCREEN), SCREEN_ROW, size).yz;
    const Camera camera = camera_of(second, size);
    const float metres = metres_of(camera, rays_of(camera, position.xy, screen).at, depths.Load(int3(int2(position.xy), 0)).x);
    return metres > 0.0f && metres < 60000.0f ? metres : 60000.0f;
}
static const uint ROOFS_KEPT = 1024;
float roofs_kept(float4 position : SV_Position) : SV_Target0   // the last two texels of the target say how much of it is used
{
    Texture2D<float4> roofs = PICTURE(bound_roofs, words[2].y, SECOND_ROOFS, heap_size(position));
    uint width, height;
    roofs.GetDimensions(width, height);
    const uint every = max(1u, max((width + ROOFS_KEPT - 1u) / ROOFS_KEPT, (height + ROOFS_KEPT - 1u) / ROOFS_KEPT));
    const uint2 at = uint2(position.xy), used = uint2(width, height) / every;
    if (at.y == ROOFS_KEPT) return at.x == 0u ? float(used.x) : float(used.y);
    return all(at < used) ? roofs.Load(int3(at * every, 0)).x : 0.0f;
}
// Before any snow is drawn: what this program reads, written out, so that the processor can compare it with what it knows.
float4 proof(float4 position : SV_Position) : SV_Target0
{
    const uint size = heap_size(position), second = words[2].y, at = uint(position.x);
    const uint camera = word_of(second, SECOND_CAMERA), snow = word_of(second, SECOND_SNOW);
    if (at == 0u) return row_of(camera, CAMERA_PLACE, size);
    if (at < 5u) return row_of(camera, CAMERA_VIEW + 16u * (at - 1u), size);
    if (at == 5u) return row_of(snow, SNOW_ROWS + 16u, size);
    Texture2D<float4> depths = PICTURE(bound_depths, words[2].x, FIRST_DEPTH, size);
    Texture2D<float4> colours = PICTURE(bound_colours, second, SECOND_COLOUR, size);
    uint2 a, b;
    depths.GetDimensions(a.x, a.y), colours.GetDimensions(b.x, b.y);
    if (at == 6u) return float4(a, b);
    float others = 0.0f;   // pictures that are not what they should be
#ifdef BOUND
    uint2 c, d, e, f, g;
    bound_stencils.GetDimensions(c.x, c.y), bound_normals.GetDimensions(d.x, d.y), bound_roofs.GetDimensions(e.x, e.y), bound_bumps.GetDimensions(f.x, f.y), bound_noises.GetDimensions(g.x, g.y);
    others = float(any(c != a)) + float(any(d != a)) + float(e.x != e.y) + float(all(f == a)) + float(all(g == a));
#endif
    return float4(row_of(word_of(second, SECOND_SCREEN), SCREEN_ROW, size).yz, others, 4711.0f);
}
