#version 450
layout(location=0) in vec4 position;
layout(location=1) in vec3 direction;
layout(location=0) out vec3 ray;
void main() { gl_Position=position; ray=direction; }
