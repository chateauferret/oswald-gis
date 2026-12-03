#version 450 core

layout(location = 0) in vec3 aPos;
layout(location = 1) in float aElevation;
layout(location = 2) in float aSelectionWeight;
layout(location = 3) in float aDensity;

uniform mat4 uModelViewProjection;

out float gSelectionWeight;
out float gElevation;
out vec3 gObjectPosition;
out float gDensity;

void main() {
    gElevation = aElevation;
    gSelectionWeight = aSelectionWeight;
    gObjectPosition = aPos;
    gDensity = aDensity;
    gl_Position = uModelViewProjection * vec4(aPos, 1.0);
}
