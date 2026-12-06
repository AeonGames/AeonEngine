Surface evaluate_surface ( SurfaceInputs inputs, vec4 diffuse_sample )
{
      Surface surface = evaluate_pbr_surface ( inputs, diffuse_sample );
      float stripe = step ( 0.5, fract ( inputs.uv.x * 12.0 ) );
      surface.base_color *= mix ( 0.35, 1.0, stripe );
      surface.roughness = mix ( surface.roughness, 0.70, stripe );
      return surface;
}
