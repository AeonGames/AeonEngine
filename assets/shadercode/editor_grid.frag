#version 450
layout(location = 0) out vec4 FragColor;
layout(location = 1) out vec4 GNormalRough;
layout(location = 2) out vec4 GSpecWeight;
layout(location = 0) flat in uint instance_index;
#ifdef VULKAN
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
void main()
{
      if ( instance_index == 0u || instance_index == LineCount - 1u )
      {
            FragColor = BorderLineColor;
      }
      else if ( instance_index == LineCount / 2u )
      {
            FragColor = CentralLineColor;
      }
      else
      {
            FragColor = instance_index % 2u == 0u ? OddLineColor : EvenLineColor;
      }
      GNormalRough = vec4 ( 0.0, 0.0, 1.0, 0.0 );
      GSpecWeight = vec4 ( 0.0 );
}
