#version 450 core

layout(location = 0) in vec3 aPos;
layout(location = 1) in float aElevation;
layout(location = 2) in float aSelectionWeight;
layout(location = 3) in float aDensity;
layout(location = 4) in float aValidity;
layout(location = 5) in float aLayerIndex;

uniform float uLayerIndex;
uniform bool uLayerStack;

out float vElevation;
out float vSelectionWeight;
out float vDensity;
out float vValidity;
out float vLayerWeight;
out float vCumulativeWeight;
out vec3 vObjectPosition;

void main() {
    vElevation = aElevation;
    vSelectionWeight = aSelectionWeight;
    vDensity = aDensity;
    vValidity = aValidity;
    vLayerWeight = uLayerStack && aLayerIndex == uLayerIndex ? aValidity : 0.0;
    vCumulativeWeight = uLayerStack && aLayerIndex <= uLayerIndex ? aValidity : 0.0;
    vObjectPosition = aPos;
    gl_Position = vec4(aPos, 1.0);
}
