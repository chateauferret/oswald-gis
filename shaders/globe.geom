#version 450 core

layout(triangles) in;
layout(triangle_strip, max_vertices = 9) out;

in float vElevation[];
in float vSelectionWeight[];
in vec3 vObjectPosition[];
in float vDensity[];
in float vValidity[];
in float vLayerWeight[];
in float vCumulativeWeight[];
in float vPositionElevation[];
in vec3 vTerrainNormal[];

out float gElevation;
out float gSelectionWeight;
out vec3 gObjectPosition;
out float gDensity;
out float gValidity;
out float gLayerWeight;
out float gCumulativeWeight;
out vec3 gTerrainNormal;
flat out vec3 gNearestElevations;
flat out vec3 gNearestSelectionWeights;
flat out vec3 gNearestDensities;
flat out vec3 gNearestValidities;
flat out vec3 gNearestLayerWeights;
flat out vec3 gNearestCumulativeWeights;
flat out vec2 gNearestScreen0;
flat out vec2 gNearestScreen1;
flat out vec2 gNearestScreen2;

uniform mat4 uModelViewProjection;
uniform bool uEquirectangular;
uniform vec2 uViewportSize;

const float PI = 3.14159265358979323846;
const float TWO_PI = 6.28318530717958647692;

vec4 projectedPosition(int index, float longitude, float offset) {
    vec3 position = vObjectPosition[index];
    if (uEquirectangular) {
        float latitude = asin(clamp(position.z, -1.0, 1.0));
        position = vec3(longitude + offset, latitude,
                        vPositionElevation[index] * (0.025 / 32767.0));
    }
    return uModelViewProjection * vec4(position, 1.0);
}

void emitVertex(int index, float longitude, float offset) {
    gElevation = vElevation[index];
    gSelectionWeight = vSelectionWeight[index];
    gObjectPosition = vObjectPosition[index];
    gDensity = vDensity[index];
    gValidity = vValidity[index];
    gLayerWeight = vLayerWeight[index];
    gCumulativeWeight = vCumulativeWeight[index];
    gl_Position = projectedPosition(index, longitude, offset);
    gTerrainNormal = vTerrainNormal[index];
    EmitVertex();
}

void main() {
    float longitude[3];
    for (int i = 0; i < 3; ++i) {
        longitude[i] = atan(vObjectPosition[i].x, -vObjectPosition[i].y);
    }
    if (uEquirectangular) {
        for (int i = 1; i < 3; ++i) {
            float difference = longitude[i] - longitude[0];
            if (difference > PI) longitude[i] -= TWO_PI;
            if (difference < -PI) longitude[i] += TWO_PI;
        }
        for (int copy = -1; copy <= 1; ++copy) {
            float offset = float(copy) * TWO_PI;
            gNearestElevations = vec3(vElevation[0], vElevation[1], vElevation[2]);
            gNearestSelectionWeights = vec3(vSelectionWeight[0], vSelectionWeight[1], vSelectionWeight[2]);
            gNearestDensities = vec3(vDensity[0], vDensity[1], vDensity[2]);
            gNearestValidities = vec3(vValidity[0], vValidity[1], vValidity[2]);
            gNearestLayerWeights = vec3(vLayerWeight[0], vLayerWeight[1], vLayerWeight[2]);
            gNearestCumulativeWeights = vec3(vCumulativeWeight[0], vCumulativeWeight[1], vCumulativeWeight[2]);
            vec2 screen0 = (projectedPosition(0, longitude[0], offset).xy /
                            projectedPosition(0, longitude[0], offset).w * 0.5 + 0.5) * uViewportSize;
            vec2 screen1 = (projectedPosition(1, longitude[1], offset).xy /
                            projectedPosition(1, longitude[1], offset).w * 0.5 + 0.5) * uViewportSize;
            vec2 screen2 = (projectedPosition(2, longitude[2], offset).xy /
                            projectedPosition(2, longitude[2], offset).w * 0.5 + 0.5) * uViewportSize;
            gNearestScreen0 = screen0;
            gNearestScreen1 = screen1;
            gNearestScreen2 = screen2;
            emitVertex(0, longitude[0], offset);
            emitVertex(1, longitude[1], offset);
            emitVertex(2, longitude[2], offset);
            EndPrimitive();
        }
    } else {
        gNearestElevations = vec3(vElevation[0], vElevation[1], vElevation[2]);
        gNearestSelectionWeights = vec3(vSelectionWeight[0], vSelectionWeight[1], vSelectionWeight[2]);
        gNearestDensities = vec3(vDensity[0], vDensity[1], vDensity[2]);
        gNearestValidities = vec3(vValidity[0], vValidity[1], vValidity[2]);
        gNearestLayerWeights = vec3(vLayerWeight[0], vLayerWeight[1], vLayerWeight[2]);
        gNearestCumulativeWeights = vec3(vCumulativeWeight[0], vCumulativeWeight[1], vCumulativeWeight[2]);
        vec4 clip0 = projectedPosition(0, longitude[0], 0.0);
        vec4 clip1 = projectedPosition(1, longitude[1], 0.0);
        vec4 clip2 = projectedPosition(2, longitude[2], 0.0);
        gNearestScreen0 = (clip0.xy / clip0.w * 0.5 + 0.5) * uViewportSize;
        gNearestScreen1 = (clip1.xy / clip1.w * 0.5 + 0.5) * uViewportSize;
        gNearestScreen2 = (clip2.xy / clip2.w * 0.5 + 0.5) * uViewportSize;
        emitVertex(0, longitude[0], 0.0);
        emitVertex(1, longitude[1], 0.0);
        emitVertex(2, longitude[2], 0.0);
        EndPrimitive();
    }
}
