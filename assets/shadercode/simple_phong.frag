#version 450
layout(location = 0) in vec3 LightIntensity;
layout ( location = 0 ) out vec4 FragColor;
layout ( location = 1 ) out vec4 GNormalRough;
layout ( location = 2 ) out vec4 GSpecWeight;

void main()
{
if(gl_FrontFacing)
{
FragColor = vec4 ( LightIntensity, 1.0 );
}
else
{
FragColor = vec4 ( 1.0,0.5,0.5, 1.0 );
}
GNormalRough = vec4 ( 0.0, 0.0, 1.0, 0.0 );
GSpecWeight = vec4 ( 0.0 );
}
