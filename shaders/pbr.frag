#version 450

#extension GL_GOOGLE_cpp_style_line_directive : require
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_demote_to_helper_invocation : require

#include "pbr_structs.glsl"

#define normalOffsetScale 2

#define M_PI 3.14159265358979323846

layout(location = 0) in vec3 i_pos;
layout(location = 1) in vec2 i_uv;
layout(location = 2) in vec3 i_nrm;
layout(location = 3) in vec4 i_tan;
layout(location = 4) flat in uint i_matid;
layout(location = 5) flat in uint i_cluster_id;
layout(location = 6) flat in uint i_lod_level;

layout(location = 0) out vec4 o_color;

layout(set = 0, binding = 0) uniform Uniform
{
  mat4 transform;
  vec3 cam_pos;
  uint debug_mode;
} uni;

layout(set = 0, binding = 1, scalar) buffer readonly Lights
{
  uint n_lights;
  vec3 u_ambient_light;
  Light u_lights[];
};

layout(set = 0, binding = 2) uniform samplerShadow u_smap_sampler;
layout(set = 0, binding = 3) uniform texture2D u_smaps[];
layout(set = 0, binding = 3) uniform textureCube u_cube_smaps[];

layout(set = 1, binding = 0) uniform sampler u_samplers[];
layout(set = 2, binding = 0) uniform texture2D u_textures[];

layout(set = 3, binding = 0, scalar) buffer readonly u_instance_buffer
{
  InstanceInfo instances[];
};

layout(set = 3, binding = 1, scalar) buffer readonly u_material_buffer
{
  MaterialInfo materials[];
};

vec3 N;
vec3 L;
vec3 H;
vec3 V;

float NdotL;

vec2 poissonDisk[12] = {
	vec2(-0.613392, 0.617481),
	vec2(0.170019, -0.040254),
	vec2(-0.299417, 0.791925),
	vec2(0.645680, 0.493210),
	vec2(-0.651784, 0.717887),
	vec2(0.421003, 0.027070),
	vec2(-0.817194, -0.271096),
	vec2(-0.705374, -0.668203),
	vec2(0.977050, -0.108615),
	vec2(0.063326, 0.142369),
	vec2(0.203528, 0.214331),
	vec2(-0.667531, 0.326090),
};

float noise(vec2 coord)
{
    return fract(dot(floor(coord), vec2(0.06711056, 0.00583715)) * 52.9829189);
}

vec3 power_factor(uint light)
{
  if(u_lights[light].is_point != 0)
  {
    vec3 d = u_lights[light].position_direction - i_pos;
    float dst2 = dot(d, d);

    L = normalize(d);
    NdotL = dot(L, N);

    if(NdotL <= 0)
      return vec3(0);

    vec3  a  = abs(d);
    float ma = max(max(a.x, a.y), a.z);

    float slope = sqrt(max(0.0, 1.0 - NdotL * NdotL));        // sin(theta)
    float texelWorld = u_lights[light].texel_size * ma;
    vec3 offsetPos = i_pos + N * (texelWorld * normalOffsetScale * slope);
    d = offsetPos - u_lights[light].position_direction;

    float bias = texelWorld * (1.0 + 2.0 * slope / max(NdotL, 0.1)); // constant + slope-scaled, in texels

    float znear = u_lights[light].znear;
    float zfar = u_lights[light].zfar;
    float mb   = max(ma - bias, znear);

    float z = zfar * (mb - znear) / ((zfar - znear) * mb);
    // Tangent basis perpendicular to d
    vec3 up = abs(d.y) < 0.99 * length(d) ? vec3(0, 1, 0) : vec3(1, 0, 0);
    vec3 t  = normalize(cross(d, up));
    vec3 b  = cross(normalize(d), t);

    float ang = 6.2831853 * noise(gl_FragCoord.xy);
    mat2 R = mat2(cos(ang), sin(ang), -sin(ang), cos(ang));

    float sum = 0.0;
    for (int i = 0; i < 12; ++i) {
        vec2 o = R * poissonDisk[i] * 1.5 * texelWorld;
        sum += texture(samplerCubeShadow(u_cube_smaps[light], u_smap_sampler), vec4(d + t * o.x + b * o.y, z));
    }

    return sum / 12.0 * u_lights[light].power * NdotL / dst2;
  }
  else
  {
    L = -u_lights[light].position_direction;
    NdotL = dot(L, N);

    if(NdotL <= 0)
      return vec3(0);

    float slope = sqrt(max(0.0, 1.0 - NdotL * NdotL));                   // sin(theta)
    vec3 offsetPos = i_pos + N * (u_lights[light].texel_size * normalOffsetScale * slope);

    vec3 depth_pos = (u_lights[light].transform * vec4(offsetPos, 1.0)).xyz;
    return textureLod(sampler2DShadow(u_smaps[light], u_smap_sampler), vec3(depth_pos.xy, depth_pos.z - 0.01), 0.0).x * u_lights[light].power * NdotL;
  }
}

vec4 get_color()
{
  vec4 baseColor = materials[i_matid].color;

  int color_tex = materials[i_matid].color_tex;
  if(color_tex >= 0)
    baseColor *= texture(sampler2D(u_textures[color_tex], u_samplers[materials[i_matid].color_samp]), i_uv);

  return baseColor;
}

vec2 get_mr()
{
  vec2 mr = vec2(materials[i_matid].metallic, materials[i_matid].roughness);
  
  int mr_tex = materials[i_matid].mr_tex;
  if(mr_tex >= 0)
    mr *= texture(sampler2D(u_textures[mr_tex], u_samplers[materials[i_matid].mr_samp]), i_uv).bg;

  return mr;
}

vec3 get_normal()
{
  vec3 normal = normalize(i_nrm);

  int nrm_tex = materials[i_matid].normal_tex;
  if(nrm_tex >= 0)
  {
    vec2 map_sample = texture(sampler2D(u_textures[nrm_tex], u_samplers[materials[i_matid].normal_samp]), i_uv).rg * 2 - 1;
    
    vec3 tang = normalize(i_tan.xyz - normal * dot(normal, i_tan.xyz));
    vec3 bitang = normalize(cross(normal, tang)) * i_tan.w;

    normal = normalize(tang * map_sample.r + bitang * map_sample.g + normal * sqrt(max(0.0, 1 - dot(map_sample, map_sample))));
  }

  return normal;
}

vec3 hash_color(uint id)
{
  uint h = id * 747796405u + 2891336453u;
  h = ((h >> ((h >> 28u) + 4u)) ^ h) * 277803737u;
  h = (h >> 22u) ^ h;
  return vec3(float(h & 255u), float((h >> 8u) & 255u), float((h >> 16u) & 255u)) / 255.0;
}

vec3 lod_color(uint lod)
{
  const vec3 palette[6] = vec3[6](
    vec3(0.18, 0.80, 0.35),
    vec3(0.95, 0.85, 0.20),
    vec3(0.95, 0.50, 0.15),
    vec3(0.90, 0.20, 0.20),
    vec3(0.75, 0.25, 0.85),
    vec3(0.20, 0.70, 0.95)
  );
  return palette[min(lod, 5u)];
}

void main()
{
  vec4 baseColor = get_color();

  switch(materials[i_matid].alpha_mode)
  {
  default:
    o_color.a = 1.0f;
    break;
  case 2:
    o_color.a = baseColor.a;
    break;
  case 1:
    if(baseColor.a < materials[i_matid].alpha_cutoff) demote;
    o_color.a = 1.0f;
    break;
  }

  N = get_normal();
  V = normalize(uni.cam_pos - i_pos);

  if(uni.debug_mode != 0u)
  {
    float shade = 0.35 + 0.65 * abs(dot(N, V));
    vec3 dbg = (uni.debug_mode == 1u) ? hash_color(i_cluster_id) : lod_color(i_lod_level);
    o_color.rgb = dbg * shade;
    return;
  }

  vec2 mr = get_mr();

  mr.g = max(mr.g, 0.045);

  float alpha2 = mr.g * mr.g;
  alpha2 *= alpha2;

  vec3 c_diff = mix(baseColor.rgb, vec3(0), mr.r);
  vec3 f0 = mix(vec3(0.04), baseColor.rgb, mr.r);

  o_color.rgb = vec3(0, 0, 0);
  float NdotV = max(dot(N, V), 1e-4);

  for(uint light = 0; light != n_lights; ++light)
  {
    // power_factor still returns shadow * NdotL (/ d² for points)
    vec3 radiance = power_factor(light);
    if(NdotL <= 0) continue;

    H = normalize(L + V);
    float VdotH = max(dot(V, H), 0.0);
    float NdotH = dot(N, H);

    vec3 F = f0 + (1 - f0) * pow(1 - VdotH, 5);

    float Vis = 0.5 / (NdotL * sqrt(NdotV * NdotV * (1 - alpha2) + alpha2)
                     + NdotV * sqrt(NdotL * NdotL * (1 - alpha2) + alpha2));

    float d = NdotH * NdotH * (alpha2 - 1) + 1;
    float D = alpha2 / (M_PI * d * d);

    vec3 material = (1 - F) * (1 / M_PI) * c_diff + F * D * Vis;
    o_color.rgb += radiance * material;   // NdotL is already inside power_factor
  }

  o_color.rgb += c_diff * u_ambient_light;
}
