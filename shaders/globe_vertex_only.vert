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
}
