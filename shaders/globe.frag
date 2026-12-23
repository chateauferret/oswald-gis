#version 450 core

in float gElevation;
in float gSelectionWeight;
in vec3 gObjectPosition;
in float gDensity;
in float gValidity;
in float gLayerWeight;
in float gCumulativeWeight;
in vec3 gTerrainNormal;

uniform sampler1D uColorLut;
uniform sampler1D uSelectionColorLut;
uniform sampler1D uDensityColorLut;
uniform bool uSelectionActive;
uniform bool uGraticuleEnabled;
uniform bool uDensityEnabled;
uniform float uDensityOpacity;
uniform float uGraticuleSpacing;
uniform vec3 uViewDirectionObject;
uniform vec3 uGraticuleColor;
uniform vec3 uHighlightedGraticuleColor;
uniform bool uEquirectangular;
uniform bool uLayerStack;
uniform float uLayerOpacity;
uniform bool uHillShadingEnabled;
uniform vec3 uSunHorizontalObject;
uniform float uSunElevation;
uniform float uSunAzimuth;
uniform float uHillShadingIntensity;

out vec4 FragColor;

vec4 GetStop(sampler1D lut, int index) {
    return texelFetch(lut, index, 0);
}

vec4 GetHypsometricColor(float elevation, sampler1D lut) {
    int count = textureSize(lut, 0) / 2;
    float t = clamp(elevation, GetStop(lut, 0).x, GetStop(lut, (count - 1) * 2).x);

    int low = 0;
    int high = count - 1;
    while (high - low > 1) {
        int middle = low + (high - low) / 2;
        if (t < GetStop(lut, middle * 2).x) {
            high = middle;
        } else {
            low = middle;
        }
    }
    vec4 lowStop = GetStop(lut, low * 2);
    vec4 highStop = GetStop(lut, high * 2);
    float blend = (t - lowStop.x) / (highStop.x - lowStop.x);
    return mix(vec4(lowStop.yzw, GetStop(lut, low * 2 + 1).x),
               vec4(highStop.yzw, GetStop(lut, high * 2 + 1).x), blend);
}

float gridLine(float coordinate) {
    float distanceToLine = abs(fract(coordinate + 0.5) - 0.5);
    float antialias = max(fwidth(coordinate), 0.0001);
    return 1.0 - smoothstep(0.5 * antialias, 1.5 * antialias, distanceToLine);
}

float highlightedLine(float angle) {
    float antialias = max(fwidth(angle), 0.0001);
    return 1.0 - smoothstep(0.5 * antialias, 1.5 * antialias, abs(angle));
}

void main() {
    if (gValidity <= 0.0 || (uLayerStack && gLayerWeight <= 0.0)) {
        discard;
    }
    float elevation = gElevation / gValidity;
    vec4 mapped = GetHypsometricColor(elevation, uColorLut);
    if (uSelectionActive) {
        mapped = mix(GetHypsometricColor(elevation, uSelectionColorLut), mapped,
                clamp(gSelectionWeight, 0.0, 1.0));
    }
    vec3 color = mapped.rgb;
    if (uDensityEnabled) {
        vec4 densityColor = GetHypsometricColor(-32767.0 + gDensity, uDensityColorLut);
        color = mix(color, densityColor.rgb, clamp(uDensityOpacity * densityColor.a, 0.0, 1.0));
    }
    vec3 normal = normalize(gObjectPosition);
    if (uHillShadingEnabled) {
        vec3 horizontal;
        if (uEquirectangular) {
            vec3 east = vec3(-normal.y, normal.x, 0.0);
            east = length(east) > 1e-5 ? normalize(east) : vec3(1.0, 0.0, 0.0);
            vec3 north = normalize(cross(normal, east));
            horizontal = sin(uSunAzimuth) * east + cos(uSunAzimuth) * north;
        } else {
            horizontal = uSunHorizontalObject - normal * dot(uSunHorizontalObject, normal);
            if (length(horizontal) < 1e-5) {
                horizontal = cross(normal, uViewDirectionObject);
            }
            horizontal = normalize(horizontal);
        }
        vec3 sun = cos(uSunElevation) * horizontal + sin(uSunElevation) * normal;
        float reliefLight = dot(normalize(gTerrainNormal), sun) - sin(uSunElevation);
        color *= clamp(1.0 + uHillShadingIntensity * reliefLight, 0.0, 1.0);
    }

    float latitude = asin(clamp(normal.z, -1.0, 1.0));
    float longitude = atan(normal.x, -normal.y);
    float graticule = 0.0;
    float equator = 0.0;
    float primeMeridian = 0.0;
    if (uGraticuleEnabled) {
        graticule = max(gridLine(latitude / uGraticuleSpacing),
                        gridLine(longitude / uGraticuleSpacing));
        equator = highlightedLine(latitude);
        primeMeridian = highlightedLine(longitude);
    }
    color = mix(color, uGraticuleColor, graticule);
    color = mix(color, uHighlightedGraticuleColor, max(equator, primeMeridian));

    if (!uEquirectangular) {
        float facing = max(dot(normal, normalize(uViewDirectionObject)), 0.0);
        float rim = pow(1.0 - facing, 3.0);
        color = mix(color, vec3(0.24, 0.62, 0.95), rim * 0.35);
    }
    FragColor = vec4(color, mapped.a * (uLayerStack
        ? uLayerOpacity * gLayerWeight / gCumulativeWeight : 1.0));
}
