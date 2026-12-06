#version 450
layout(location=0) in vec2 uv;
layout(location=0) out vec4 color;
void main() {
    // Arrow tip at the exact click position. A dark edge stays visible on bright terrain.
    float x = uv.x * 20.0;
    float y = uv.y * 26.0;
    float right = min(y * 0.78 + 1.0, 17.0);
    float bottom = max(13.0 - x * 0.42, 0.0);
    bool head = x <= right && y <= 17.0 && (x <= 4.0 || y <= bottom + x * 0.72);
    bool stem = y >= 12.0 && y <= 23.0 && abs(x - (0.50*y - 1.0)) < 2.4;
    if (!head && !stem) discard;
    bool edge = x < 1.3 || x > right - 1.4 || (stem && abs(x - (0.50*y - 1.0)) > 1.2);
    color = edge ? vec4(0.01,0.07,0.03,1) : vec4(0.25,1,0.52,1);
}
