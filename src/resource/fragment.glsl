#version 330 core
out vec4 FragColor;

in vec3 Normal;
in vec3 FragPos;
in vec4 VertexColor;
in vec2 TexCoords;
in float FogDistance;

uniform vec4 flatColor;
uniform sampler2D tileTexture;
uniform sampler2D texture_diffuse1;
uniform bool useFlatColor;
uniform bool useVertexColor;
uniform bool useTexture;
uniform bool useUiTexture;
uniform bool useAlphaTexture;
uniform bool useFog;
uniform sampler2D uiTexture;
uniform vec4 fogColor;
uniform float fogStart;
uniform float fogEnd;

// View > Rendered: the scene's lights, in render coordinates, their colours scaled by power and exposure. With none,
// the scene is lit by one fixed light, as in View > Material Preview.
const int MAX_LIGHTS = 32;
uniform int lightCount;
uniform vec3 lightPositions[MAX_LIGHTS];
uniform vec3 lightDirections[MAX_LIGHTS];
// A directional light lights only inside its box, framed by its x and y axes and its -direction.
uniform vec3 lightAxesX[MAX_LIGHTS];
uniform vec3 lightAxesY[MAX_LIGHTS];
uniform vec3 lightHalfSizes[MAX_LIGHTS];
uniform vec3 lightColors[MAX_LIGHTS];
uniform float lightRanges[MAX_LIGHTS];
uniform float lightCosOuter[MAX_LIGHTS];
uniform float lightCosInner[MAX_LIGHTS];
uniform int lightKinds[MAX_LIGHTS]; // 0 directional, 1 point, 2 spot
uniform float lightExposure;

vec3 sceneLighting(vec3 norm) {
    vec3 radiance = vec3(0.0);
    for (int i = 0; i < lightCount; ++i) {
        vec3 toLight;
        float attenuation = 1.0;
        if (lightKinds[i] == 0) {
            toLight = -lightDirections[i];
            vec3 halfSize = lightHalfSizes[i];
            if (halfSize.x > 0.0) {
                vec3 offset = FragPos - lightPositions[i];
                vec3 local = abs(vec3(dot(offset, lightAxesX[i]), dot(offset, lightAxesY[i]),
                    dot(offset, lightDirections[i])));
                // Fades out over the last tenth of the box.
                vec3 inside = clamp((halfSize - local) / max(halfSize * 0.1, vec3(0.001)), 0.0, 1.0);
                attenuation = inside.x * inside.y * inside.z;
            }
        } else {
            vec3 offset = lightPositions[i] - FragPos;
            float distance = length(offset);
            toLight = offset / max(distance, 0.0001);
            float falloff = clamp(1.0 - distance / lightRanges[i], 0.0, 1.0);
            attenuation = falloff * falloff;
            if (lightKinds[i] == 2) {
                float cosAngle = dot(-toLight, lightDirections[i]);
                attenuation *= smoothstep(lightCosOuter[i], lightCosInner[i], cosAngle);
            }
        }
        radiance += lightColors[i] * attenuation * max(dot(norm, toLight), 0.0);
    }
    // Exposure tone mapping, with a little ambient light so that unlit surfaces keep their shape.
    return vec3(0.04) + (vec3(1.0) - exp(-radiance * lightExposure));
}

void main()
{
    vec4 outputColor;
    if (useFlatColor) {
        if (useVertexColor) {
            outputColor = VertexColor;
        } else {
            outputColor = flatColor;
        }
        outputColor.a *= flatColor.a;
        if (useUiTexture) {
            vec4 sampled = texture(uiTexture, TexCoords);
            if (useAlphaTexture) {
                outputColor.a *= sampled.r;
            } else {
                outputColor.rgb *= sampled.rgb;
                outputColor.a *= sampled.a;
            }
        }
    } else {
        vec3 norm = normalize(Normal);
        vec3 lightDir = normalize(vec3(0.5, 0.866, 0.5));
        float diff = max(dot(norm, lightDir), 0.0);
        float ambientStrength = 0.1;
        vec3 lightIntensity = lightCount > 0 ? sceneLighting(norm) : vec3(ambientStrength + diff);

        vec4 texColor;
        if (useTexture) {
            texColor = texture(texture_diffuse1, TexCoords);
        } else {
            vec3 blending = abs(normalize(Normal));
            blending = normalize(max(blending, 0.00001));
            float b = (blending.x + blending.y + blending.z);
            blending /= b;

            vec4 xaxis = texture(tileTexture, FragPos.yz);
            vec4 yaxis = texture(tileTexture, FragPos.xz);
            vec4 zaxis = texture(tileTexture, FragPos.xy);
            texColor = xaxis * blending.x + yaxis * blending.y + zaxis * blending.z;
        }

        vec3 result = lightIntensity * texColor.rgb;
        if (flatColor.rgb != vec3(1.0, 1.0, 1.0) || flatColor.a != 1.0) {
            result *= flatColor.rgb;
        }

        float alpha = texColor.a * flatColor.a;
        if (alpha < 0.1) {
            discard;
        }
        outputColor = vec4(result, alpha);
    }

    if (useFog) {
        float fogFactor = clamp((fogEnd - FogDistance) / (fogEnd - fogStart), 0.0, 1.0);
        outputColor.rgb = mix(fogColor.rgb, outputColor.rgb, fogFactor);
    }
    FragColor = outputColor;
}