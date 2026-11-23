// GPU noise library for compute shaders. Not a standalone shader: include it after
// #version with
//     #include "noise.glsl"
// in a shader loaded through ComputeContext::LoadProgram(path), which resolves quoted
// includes relative to the including file. Set uNoiseSeed to the seed folded to 32 bits.
//
// All functions return values in [-1, 1] except warp_x/y/z, which return a displaced
// coordinate. Fractals accept 1-16 octaves and nonnegative frequency, lacunarity and
// persistence, returning 0 for invalid arguments. These approximate, but are not
// bit-identical to, the FastNoise2 functions used by CPU brush scripts.
uniform uint uNoiseSeed;

uint noiseHash(ivec3 cell) {
    uint value = uint(cell.x) * 0x8da6b343u ^ uint(cell.y) * 0xd8163841u ^
                 uint(cell.z) * 0xcb1ab31fu ^ uNoiseSeed;
    value ^= value >> 16u;
    value *= 0x7feb352du;
    value ^= value >> 15u;
    value *= 0x846ca68bu;
    value ^= value >> 16u;
    return value;
}
float latticeNoise(ivec3 cell) {
    return float(noiseHash(cell)) * (2.0 / 4294967295.0) - 1.0;
}
float valuenoise(vec3 point) {
    ivec3 cell = ivec3(floor(point));
    vec3 f = fract(point);
    f = f * f * (3.0 - 2.0 * f);
    float a = mix(latticeNoise(cell + ivec3(0,0,0)),
                  latticeNoise(cell + ivec3(1,0,0)), f.x);
    float b = mix(latticeNoise(cell + ivec3(0,1,0)),
                  latticeNoise(cell + ivec3(1,1,0)), f.x);
    float c = mix(latticeNoise(cell + ivec3(0,0,1)),
                  latticeNoise(cell + ivec3(1,0,1)), f.x);
    float d = mix(latticeNoise(cell + ivec3(0,1,1)),
                  latticeNoise(cell + ivec3(1,1,1)), f.x);
    return mix(mix(a, b, f.y), mix(c, d, f.y), f.z);
}
float valuenoise(float px, float py, float pz) {
    return valuenoise(vec3(px, py, pz));
}
vec3 noiseGradient(ivec3 cell) {
    uint h = noiseHash(cell) % 12u;
    if (h == 0u) return vec3(1,1,0);
    if (h == 1u) return vec3(-1,1,0);
    if (h == 2u) return vec3(1,-1,0);
    if (h == 3u) return vec3(-1,-1,0);
    if (h == 4u) return vec3(1,0,1);
    if (h == 5u) return vec3(-1,0,1);
    if (h == 6u) return vec3(1,0,-1);
    if (h == 7u) return vec3(-1,0,-1);
    if (h == 8u) return vec3(0,1,1);
    if (h == 9u) return vec3(0,-1,1);
    if (h == 10u) return vec3(0,1,-1);
    return vec3(0,-1,-1);
}
float simplex(vec3 point) {
    const float F3 = 1.0 / 3.0;
    const float G3 = 1.0 / 6.0;
    ivec3 cell = ivec3(floor(point + dot(point, vec3(F3))));
    vec3 p0 = point - (vec3(cell) - dot(vec3(cell), vec3(G3)));
    ivec3 i1;
    ivec3 i2;
    if (p0.x >= p0.y) {
        if (p0.y >= p0.z) { i1 = ivec3(1,0,0); i2 = ivec3(1,1,0); }
        else if (p0.x >= p0.z) { i1 = ivec3(1,0,0); i2 = ivec3(1,0,1); }
        else { i1 = ivec3(0,0,1); i2 = ivec3(1,0,1); }
    } else {
        if (p0.y < p0.z) { i1 = ivec3(0,0,1); i2 = ivec3(0,1,1); }
        else if (p0.x < p0.z) { i1 = ivec3(0,1,0); i2 = ivec3(0,1,1); }
        else { i1 = ivec3(0,1,0); i2 = ivec3(1,1,0); }
    }
    vec3 p1 = p0 - vec3(i1) + G3;
    vec3 p2 = p0 - vec3(i2) + 2.0 * G3;
    vec3 p3 = p0 - 1.0 + 3.0 * G3;
    float n0 = 0.0, n1 = 0.0, n2 = 0.0, n3 = 0.0;
    float t0 = 0.6 - dot(p0,p0), t1 = 0.6 - dot(p1,p1);
    float t2 = 0.6 - dot(p2,p2), t3 = 0.6 - dot(p3,p3);
    if (t0 > 0.0) { t0 *= t0; n0 = t0*t0*dot(noiseGradient(cell),p0); }
    if (t1 > 0.0) { t1 *= t1; n1 = t1*t1*dot(noiseGradient(cell+i1),p1); }
    if (t2 > 0.0) { t2 *= t2; n2 = t2*t2*dot(noiseGradient(cell+i2),p2); }
    if (t3 > 0.0) { t3 *= t3; n3 = t3*t3*dot(noiseGradient(cell+1),p3); }
    return clamp(32.0 * (n0+n1+n2+n3), -1.0, 1.0);
}
float simplex(float px, float py, float pz) { return simplex(vec3(px,py,pz)); }
float fractalNoise(vec3 point, float frequency, float lacunarity,
                   float persistence, int octaves, bool useValue) {
    if (octaves < 1 || octaves > 16 || isnan(frequency) || isinf(frequency) ||
        frequency < 0.0 || isnan(lacunarity) || isinf(lacunarity) || lacunarity < 0.0 ||
        isnan(persistence) || isinf(persistence) || persistence < 0.0) return 0.0;
    float total = 0.0, norm = 0.0, amplitude = 1.0;
    point *= frequency;
    for (int octave = 0; octave < 16; ++octave) {
        if (octave >= octaves) break;
        total += (useValue ? valuenoise(point) : simplex(point)) * amplitude;
        norm += amplitude;
        point *= lacunarity;
        amplitude *= persistence;
    }
    return norm > 0.0 ? clamp(total / norm, -1.0, 1.0) : 0.0;
}
float fbm(float px, float py, float pz, float frequency, float lacunarity,
          float persistence, int octaves) {
    return fractalNoise(vec3(px,py,pz),frequency,lacunarity,persistence,octaves,false);
}
float valuefbm(float px, float py, float pz, float frequency, float lacunarity,
               float persistence, int octaves) {
    return fractalNoise(vec3(px,py,pz),frequency,lacunarity,persistence,octaves,true);
}
float billow(float px, float py, float pz, float frequency, float lacunarity,
             float persistence, int octaves) {
    return 2.0 * abs(fbm(px,py,pz,frequency,lacunarity,persistence,octaves)) - 1.0;
}
float ridged(float px, float py, float pz, float frequency, float lacunarity,
             float persistence, int octaves) {
    return 1.0 - 2.0 * abs(fbm(px,py,pz,frequency,lacunarity,persistence,octaves));
}
float spectral(float px, float py, float pz, float frequency,
               float exponent, float resolution) {
    if (resolution < 8.0 || resolution > 128.0 || isnan(resolution) ||
        isinf(resolution) || exponent < -4.0 || exponent > 8.0 ||
        isnan(exponent) || isinf(exponent)) return 0.0;
    int octaves = clamp(int(round(log2(resolution))), 1, 16);
    return fractalNoise(vec3(px,py,pz),frequency,2.0,pow(2.0,-exponent),octaves,true);
}
vec3 warpPoint(vec3 point, float frequency, float strength, float lacunarity,
               float persistence, int octaves) {
    vec3 displacement = vec3(
        fractalNoise(point + vec3(19.1, 7.7, 3.4),frequency,lacunarity,persistence,octaves,false),
        fractalNoise(point + vec3(5.2, 31.7, 11.3),frequency,lacunarity,persistence,octaves,false),
        fractalNoise(point + vec3(13.8, 2.9, 27.1),frequency,lacunarity,persistence,octaves,false));
    return point + displacement * strength;
}
float warp_x(float px, float py, float pz, float frequency, float strength,
             float lacunarity, float persistence, int octaves) {
    return warpPoint(vec3(px,py,pz),frequency,strength,lacunarity,persistence,octaves).x;
}
float warp_y(float px, float py, float pz, float frequency, float strength,
             float lacunarity, float persistence, int octaves) {
    return warpPoint(vec3(px,py,pz),frequency,strength,lacunarity,persistence,octaves).y;
}
float warp_z(float px, float py, float pz, float frequency, float strength,
             float lacunarity, float persistence, int octaves) {
    return warpPoint(vec3(px,py,pz),frequency,strength,lacunarity,persistence,octaves).z;
}
