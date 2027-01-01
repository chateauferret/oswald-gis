#version 450 core

in float gElevation;
in float gSelectionWeight;
in vec3 gObjectPosition;
in float gDensity;
in float gValidity;
in float gLayerWeight;
in float gCumulativeWeight;
in vec3 gTerrainNormal;
flat in vec3 gNearestElevations;
flat in vec3 gNearestSelectionWeights;
flat in vec3 gNearestDensities;
flat in vec3 gNearestValidities;
flat in vec3 gNearestLayerWeights;
flat in vec3 gNearestCumulativeWeights;
flat in vec2 gNearestScreen0;
flat in vec2 gNearestScreen1;
flat in vec2 gNearestScreen2;

uniform sampler1D uColorLut;
uniform sampler1D uSelectionColorLut;
uniform sampler1D uDensityColorLut;
uniform bool uColorInterpolate;
uniform bool uSelectionColorInterpolate;
uniform bool uDensityColorInterpolate;
uniform bool uNearestVertexColors;
uniform bool uSelectionActive;
uniform bool uGraticuleEnabled;
uniform bool uDensityEnabled;
uniform float uDensityOpacity;
uniform float uGraticuleSpacing;
uniform float uGraticuleMinorSpacing;
uniform bool uGraticuleMinorEnabled;
uniform vec3 uGraticuleMinorColor;
uniform int uGraticuleMajorWeight;
uniform int uGraticuleMinorWeight;
uniform int uGraticuleMajorStyle;
uniform int uGraticuleMinorStyle;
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
uniform float uGraticuleObliquity;
uniform bool uGraticuleTropicsEnabled;
uniform vec3 uGraticuleTropicsColor;
uniform int uGraticuleTropicsWeight;
uniform int uGraticuleTropicsStyle;
uniform bool uGraticulePolarEnabled;
uniform vec3 uGraticulePolarColor;
uniform int uGraticulePolarWeight;
uniform int uGraticulePolarStyle;

out vec4 FragColor;

vec4 GetStop(sampler1D lut, int index) {
    return texelFetch(lut, index, 0);
}

vec4 GetHypsometricColor(float elevation, sampler1D lut, bool interpolate) {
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
    vec4 result = mix(vec4(lowStop.yzw, GetStop(lut, low * 2 + 1).x),
                      vec4(highStop.yzw, GetStop(lut, high * 2 + 1).x), blend);
    if (!interpolate) result.rgb = lowStop.yzw;
    return result;
}

float gridLine(float coordinate, int weight, int style) {
    float distanceToLine = abs(fract(coordinate + 0.5) - 0.5);
    float antialias = max(fwidth(coordinate), 0.0001);
    float thickness = (0.5 + float(clamp(weight, 1, 10)) * 0.22) * antialias;
    float line = 1.0 - smoothstep(thickness * 0.5, thickness * 1.5, distanceToLine);
    if (style == 1) {
        float companion = abs(fract(coordinate + 0.5 + 0.7 * antialias) - 0.5);
        line = max(line, 1.0 - smoothstep(thickness * 0.5, thickness * 1.5, companion));
    } else if (style == 2) {
        line *= step(0.25, fract(coordinate * 2.0));
    } else if (style == 3) {
        float dotCell = fract(coordinate * 2.0);
        line *= 1.0 - smoothstep(0.18, 0.32, abs(dotCell - 0.5));
    }
    return line;
}

float highlightedLine(float angle) {
    float antialias = max(fwidth(angle), 0.0001);
    return 1.0 - smoothstep(0.5 * antialias, 1.5 * antialias, abs(angle));
}

float specialLatitudeLine(float latitude, float target, int weight, int style) {
    float antialias = max(fwidth(latitude), 0.0001);
    float thickness = (0.5 + float(clamp(weight, 1, 10)) * 0.22) * antialias;
    float line = 1.0 - smoothstep(thickness * 0.5, thickness * 1.5,
                                  abs(latitude - target));
    if (style == 1) {
        float companion = abs(latitude - (target + 0.7 * antialias));
        line = max(line, 1.0 - smoothstep(thickness * 0.5, thickness * 1.5, companion));
    } else if (style == 2) {
        line *= step(0.25, fract(latitude * 2.0));
    } else if (style == 3) {
        float dotCell = fract(latitude * 2.0);
        line *= 1.0 - smoothstep(0.18, 0.32, abs(dotCell - 0.5));
    }
    return line;
}

void main() {
    float elevation = gElevation;
    float selectionWeight = gSelectionWeight;
    float density = gDensity;
    float validity = gValidity;
    float layerWeight = gLayerWeight;
    float cumulativeWeight = gCumulativeWeight;
    if (uNearestVertexColors) {
        vec2 pixel = gl_FragCoord.xy;
        float distance0 = dot(pixel - gNearestScreen0, pixel - gNearestScreen0);
        float distance1 = dot(pixel - gNearestScreen1, pixel - gNearestScreen1);
        float distance2 = dot(pixel - gNearestScreen2, pixel - gNearestScreen2);
        int nearest = distance0 <= distance1 && distance0 <= distance2 ? 0
                    : distance1 <= distance2 ? 1 : 2;
        elevation = gNearestElevations[nearest];
        selectionWeight = gNearestSelectionWeights[nearest];
        density = gNearestDensities[nearest];
        validity = gNearestValidities[nearest];
        layerWeight = gNearestLayerWeights[nearest];
        cumulativeWeight = gNearestCumulativeWeights[nearest];
    }
    if (validity <= 0.0 || (uLayerStack && layerWeight <= 0.0)) {
        discard;
    }
    elevation /= max(validity, 1e-8);
    vec4 mapped = GetHypsometricColor(elevation, uColorLut, uColorInterpolate);
    if (uSelectionActive) {
        mapped = mix(GetHypsometricColor(elevation, uSelectionColorLut,
                                         uSelectionColorInterpolate), mapped,
                clamp(selectionWeight, 0.0, 1.0));
    }
    vec3 color = mapped.rgb;
    if (uDensityEnabled) {
        vec4 densityColor = GetHypsometricColor(-32767.0 + density, uDensityColorLut,
                            uDensityColorInterpolate);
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
        float majorLat = gridLine(latitude / uGraticuleSpacing,
                                  uGraticuleMajorWeight, uGraticuleMajorStyle);
        float majorLon = gridLine(longitude / uGraticuleSpacing,
                                  uGraticuleMajorWeight, uGraticuleMajorStyle);
        float major = max(majorLat, majorLon);
        float minor = 0.0;
        if (uGraticuleMinorEnabled) {
            float minorLat = gridLine(latitude / uGraticuleMinorSpacing,
                                      uGraticuleMinorWeight, uGraticuleMinorStyle);
            float minorLon = gridLine(longitude / uGraticuleMinorSpacing,
                                      uGraticuleMinorWeight, uGraticuleMinorStyle);
            minor = max(minorLat, minorLon);
        }
        graticule = max(minor, major);
        equator = highlightedLine(latitude);
        primeMeridian = highlightedLine(longitude);
        color = mix(color, uGraticuleMinorColor, minor);
        color = mix(color, uGraticuleColor, major);

        float tropics = 0.0;
        if (uGraticuleTropicsEnabled) {
            tropics = max(specialLatitudeLine(latitude, uGraticuleObliquity,
                                              uGraticuleTropicsWeight, uGraticuleTropicsStyle),
                          specialLatitudeLine(latitude, -uGraticuleObliquity,
                                              uGraticuleTropicsWeight, uGraticuleTropicsStyle));
        }
        float polarCircles = 0.0;
        if (uGraticulePolarEnabled) {
            float polarLatitude = radians(90.0) - uGraticuleObliquity;
            polarCircles = max(specialLatitudeLine(latitude, polarLatitude,
                                                   uGraticulePolarWeight, uGraticulePolarStyle),
                               specialLatitudeLine(latitude, -polarLatitude,
                                                   uGraticulePolarWeight, uGraticulePolarStyle));
        }
        color = mix(color, uGraticuleTropicsColor, tropics);
        color = mix(color, uGraticulePolarColor, polarCircles);
    }
    color = mix(color, uHighlightedGraticuleColor, max(equator, primeMeridian));
    if (!uEquirectangular) {
        float facing = max(dot(normal, normalize(uViewDirectionObject)), 0.0);
        float rim = pow(1.0 - facing, 3.0);
        color = mix(color, vec3(0.24, 0.62, 0.95), rim * 0.35);
    }
    FragColor = vec4(color, mapped.a * (uLayerStack
        ? uLayerOpacity * layerWeight / cumulativeWeight : 1.0));
}
