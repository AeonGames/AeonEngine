Surface evaluate_pbr_surface ( SurfaceInputs inputs, vec4 diffuse_sample )
{
      Surface surface;
      vec3 N = normalize ( inputs.normal );
      vec3 tangent_normal = texture ( NormalMap, inputs.uv ).xyz * 2.0 - 1.0;
      surface.normal = normalize ( mat3 ( inputs.tangent, inputs.bitangent, N ) * tangent_normal );
      surface.base_color = BaseColorFactor.rgb * srgb_to_linear ( diffuse_sample.rgb );
      surface.metallic = MetallicFactor * texture ( MetallicMap, inputs.uv ).r;
      surface.roughness = clamp ( RoughnessFactor * texture ( RoughnessMap, inputs.uv ).r, 0.045, 1.0 );
      surface.occlusion = texture ( OcclusionMap, inputs.uv ).r;
      surface.emissive = EmissiveFactor * srgb_to_linear ( texture ( EmissiveMap, inputs.uv ).rgb );
      surface.alpha = diffuse_sample.a * BaseColorFactor.a;
      return surface;
}

#ifndef AEON_CUSTOM_SURFACE
#define evaluate_surface evaluate_pbr_surface
#endif
