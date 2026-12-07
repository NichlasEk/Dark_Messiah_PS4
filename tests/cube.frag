#version 450
layout(set=0,binding=2) uniform samplerCube env;
layout(location=0) in vec3 ray;
layout(location=0) out vec4 color;
void main() { color=texture(env,ray); }
