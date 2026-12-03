#version 450 core

layout(location = 0) in vec3 aPos;
layout(location = 1) in float aElevation;
layout(location = 2) in float aSelectionWeight;
layout(location = 3) in float aDensity;

out float vElevation;
out float vSelectionWeight;
out float vDensity;
out vec3 vObjectPosition;

void main() {
    vElevation = aElevation;
    vSelectionWeight = aSelectionWeight;
    vDensity = aDensity;
    vObjectPosition = aPos;
    gl_Position = vec4(aPos, 1.0);
}
