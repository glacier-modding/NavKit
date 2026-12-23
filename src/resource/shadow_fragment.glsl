#version 330 core
in vec2 TexCoords;

uniform sampler2D diffuseTexture;
uniform bool isCutout;

void main()
{
    // Leaves and fences cast the shadow of what is drawn of them.
    if (isCutout && texture(diffuseTexture, TexCoords).a < 0.5) {
        discard;
    }
}
