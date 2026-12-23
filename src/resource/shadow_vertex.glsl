#version 330 core
layout (location = 0) in vec3 aPos;
layout (location = 3) in vec2 aTexCoords;

out vec2 TexCoords;

uniform mat4 lightViewProjection;

void main()
{
    gl_Position = lightViewProjection * vec4(aPos, 1.0);
    TexCoords = aTexCoords;
}
