#version 450 core

layout(location = 0) in vec3 aPos;
layout(location = 1) in float aElevation;
layout(location = 2) in float aSelectionWeight;
layout(location = 3) in float aDensity;
layout(location = 4) in float aValidity;
layout(location = 5) in float aLayerIndex;
layout(location = 6) in float aPositionElevation;
layout(location = 7) in vec3 aTerrainNormal;

uniform bool uLayerStack;

out float vElevation;
out float vSelectionWeight;
out float vDensity;
out float vValidity;
out float vLayerWeight;
out float vCumulativeWeight;
out float vPositionElevation;
out vec3 vObjectPosition;
out vec3 vTerrainNormal;

void main() {
    vElevation = aElevation;
    vSelectionWeight = aSelectionWeight;
    vDensity = aDensity;
    vValidity = aValidity;
    vLayerWeight = aValidity;
    vCumulativeWeight = aLayerIndex;
    vPositionElevation = uLayerStack ? aPositionElevation : aElevation;
    vObjectPosition = aPos;
    vTerrainNormal = aTerrainNormal;
    gl_Position = vec4(aPos, 1.0);
}
