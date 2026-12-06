#version 450
#ifndef VULKAN
#extension GL_ARB_shader_draw_parameters : require
#endif
#if defined(VULKAN)
layout(set = 0, binding = 0, std140)
#else
layout(binding = 0, std140)
#endif
uniform Matrices
{
      mat4 ProjectionMatrix;
      mat4 ViewMatrix;
};
#if defined(VULKAN)
layout(set = 1, binding = 0, std140)
#else
layout(binding = 1, std140)
#endif
uniform Material
{
      vec4 OddLineColor;
      vec4 EvenLineColor;
      vec4 CentralLineColor;
      vec4 BorderLineColor;
      vec3 Scale;
      vec3 StartingPosition;
      vec3 Offset;
      uint LineCount;
};
layout(location = 0) in vec3 VertexPosition;
layout(location = 0) flat out uint instance_index;
void main()
{
#ifdef VULKAN
      instance_index = uint ( gl_InstanceIndex );
#else
      instance_index = uint ( gl_InstanceID + gl_BaseInstanceARB );
#endif
      gl_Position = ProjectionMatrix * ViewMatrix *
                    vec4 ( StartingPosition + ( VertexPosition * Scale ) + ( Offset * float ( instance_index ) ), 1.0 );
}
