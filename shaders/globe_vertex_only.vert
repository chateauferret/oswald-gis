#version 450 core

layout(location = 0) in vec3 aPos;
layout(location = 1) in float aElevation;
layout(location = 2) in float aSelectionWeight;
layout(location = 3) in float aDensity;
layout(location = 4) in float aValidity;
layout(location = 5) in float aLayerIndex;
layout(location = 7) in vec3 aTerrainNormal;

uniform mat4 uModelViewProjection;
uniform bool uLayerStack;

out float gSelectionWeight;
out float gElevation;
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
uniform vec2 uViewportSize;

void main() {
    gElevation = aElevation;
    gSelectionWeight = aSelectionWeight;
    gObjectPosition = aPos;
    gDensity = aDensity;
    gValidity = aValidity;
    gLayerWeight = aValidity;
    gCumulativeWeight = aLayerIndex;
    gTerrainNormal = aTerrainNormal;
    gl_Position = uModelViewProjection * vec4(aPos, 1.0);
    gNearestElevations = vec3(aElevation);
    gNearestSelectionWeights = vec3(aSelectionWeight);
    gNearestDensities = vec3(aDensity);
    gNearestValidities = vec3(aValidity);
    gNearestLayerWeights = vec3(aValidity);
    gNearestCumulativeWeights = vec3(aLayerIndex);
    vec2 screen = (gl_Position.xy / gl_Position.w * 0.5 + 0.5) * uViewportSize;
    gNearestScreen0 = screen;
    gNearestScreen1 = screen;
    gNearestScreen2 = screen;
}
