// The fixed function pipeline of Direct3D 8 as GLSL ES 3.0, see WebFixedFunction.h. The conventions of
// Direct3D: matrices multiply row vectors (the uniforms hold them as they are, and GLSL multiplies
// column vectors by them: the same product), clip space z runs from 0 to w, pixel centers lie on whole
// coordinates. The device draws into framebuffers whose first row is the top of the picture, as in
// Direct3D, and turns the back buffer over when it presents it.
#include "WebFixedFunction.h"
#include "WebDeviceStats.h"

#include <d3d8.h>

#include <cstdarg>
#include <cstdio>
#include <string>
#include <unordered_map>

namespace WebFF
{

uint64_t Key::hash() const
{
	const uint8_t* bytes = reinterpret_cast<const uint8_t*>(this);
	uint64_t h = 1469598103934665603ull;
	for (size_t i = 0; i < sizeof(*this); ++i)
		h = (h ^ bytes[i]) * 1099511628211ull;
	return h;
}

namespace
{

std::string format(const char* text, ...)
{
	char buffer[1024];
	va_list args;
	va_start(args, text);
	vsnprintf(buffer, sizeof(buffer), text, args);
	va_end(args);
	return buffer;
}

// ----------------------------------------------------------------------------------------------
// The vertex shader
// ----------------------------------------------------------------------------------------------

std::string materialColor(const Key& key, uint8_t source, const char* material)
{
	if (source == D3DMCS_COLOR1)
		return "diffuseIn";
	if (source == D3DMCS_COLOR2)
		return "specularIn";
	return material;
}

std::string vertexShader(const Key& key)
{
	std::string s = "#version 300 es\nprecision highp float;\n";
	s += format("layout(location=%d) in vec4 a_position;\n", ATTR_POSITION);
	if (key.hasNormal)
		s += format("layout(location=%d) in vec3 a_normal;\n", ATTR_NORMAL);
	if (key.hasDiffuse)
		s += format("layout(location=%d) in vec4 a_diffuse;\n", ATTR_DIFFUSE);
	if (key.hasSpecular)
		s += format("layout(location=%d) in vec4 a_specular;\n", ATTR_SPECULAR);
	for (int i = 0; i < key.texcoordCount; ++i)
		s += format("layout(location=%d) in vec4 a_tex%d;\n", ATTR_TEXCOORD0 + i, i);
	// TheSuperHackers @feature tedovichka 16/11/2026 The modern renderer, an instanced draw: the world-view matrix of
	// the instance in place of the uniform, and its lights from its set of the frame's table (the texture
	// u_lightSets), which holds them in the space of the world: u_view takes them into the camera's.
	if (key.instanced)
	{
		for (int i = 0; i < ATTR_INSTANCE_COUNT; ++i)
			s += format("layout(location=%d) in vec4 i_data%d;\n", ATTR_INSTANCE0 + i, i);
		s += "uniform mat4 u_view;\nuniform highp sampler2D u_lightSets;\n";
		if (key.instanced == 3)
			s += format("layout(location=%d) in vec4 a_blend;\nuniform highp sampler2D u_bones;\n", ATTR_BLEND);
	}

	s += "uniform mat4 u_worldView;\nuniform mat4 u_projection;\n";
	s += format("uniform mat4 u_texMatrix[%d];\n", MAX_STAGES);
	s += "uniform vec4 u_viewport;\nuniform vec2 u_pixelOffset;\n";
	s += format("uniform vec4 u_material[%d];\nuniform vec4 u_lighting[%d];\nuniform vec4 u_ambient;\n", MATERIAL_VECTORS, LIGHTING_VECTORS);
	s += "uniform vec4 u_fogParams;\n";

	s += "out vec4 v_diffuse;\nout vec4 v_specular;\nout float v_fog;\n";
	for (int i = 0; i < key.stageCount; ++i)
		s += format("out vec4 v_tex%d;\n", i);
	// TheSuperHackers @feature tedovichka 16/11/2026 A draw of sprites: the slot of the vertex's texture and its
	// blending, its second texture coordinates, the same at the three corners of a triangle.
	if (key.sprites)
		s += "flat out vec2 v_sprite;\n";

	// The world-view matrix: the uniform, or that of the instance (below).
	const char* worldView = key.instanced ? "worldView" : "u_worldView";
	s += "void main() {\n";
	s += "\tgl_PointSize = 1.0;\n";
	// D3DCOLOR is BGRA in memory.
	s += key.hasDiffuse ? "\tvec4 diffuseIn = a_diffuse.zyxw;\n" : "\tvec4 diffuseIn = vec4(1.0);\n";
	s += key.hasSpecular ? "\tvec4 specularIn = a_specular.zyxw;\n" : "\tvec4 specularIn = vec4(0.0);\n";

	if (key.rhw)
	{
		// Transformed vertices: x, y in pixels of the screen, z the depth, w its reciprocal. The pixel
		// centers of Direct3D lie half a pixel before those of GL.
		s += "\tfloat w = a_position.w != 0.0 ? 1.0 / a_position.w : 1.0;\n";
		s += "\tvec2 ndc = (a_position.xy + 0.5 - u_viewport.xy) / u_viewport.zw * 2.0 - 1.0;\n";
		s += "\tgl_Position = vec4(ndc, a_position.z * 2.0 - 1.0, 1.0) * w;\n";
		s += "\tvec4 viewPosition = vec4(0.0, 0.0, a_position.z, 1.0);\n";
		s += "\tvec3 viewNormal = vec3(0.0, 0.0, 1.0);\n";
	}
	else
	{
		// The same product as with the uniform, from a matrix of the same numbers: an instanced draw and a draw of
		// Direct3D of one mesh give a vertex the same place.
		if (key.instanced == 3)
		{
			// TheSuperHackers @feature tedovichka 16/11/2026 A skin (DX8Modern::KIND_SKINNED): a vertex names its bone
			// among those of its hierarchy, which start at the instance's first bone in the frame's table (the texture
			// u_bones, three texels a bone: the rows of its Matrix3D). The bone takes the vertex and its normal into
			// the world, as MeshGeometryClass::get_deformed_vertices does on the CPU; the view takes them on.
			s += "\tint bone = int(i_data3.y) + int(a_blend.x + a_blend.y * 256.0 + 0.5);\n";
			s += format("\tivec2 boneAt = ivec2((bone %% %d) * 3, bone / %d);\n", BONES_PER_ROW, BONES_PER_ROW);
			s += "\tvec4 bone0 = texelFetch(u_bones, boneAt, 0);\n";
			s += "\tvec4 bone1 = texelFetch(u_bones, boneAt + ivec2(1, 0), 0);\n";
			s += "\tvec4 bone2 = texelFetch(u_bones, boneAt + ivec2(2, 0), 0);\n";
			s += "\tvec4 restPosition = vec4(a_position.xyz, 1.0);\n";
			s += "\tvec4 viewPosition = u_view * vec4(dot(bone0, restPosition), dot(bone1, restPosition), dot(bone2, restPosition), 1.0);\n";
		}
		else if (key.instanced)
			s += "\tmat4 worldView = mat4(vec4(i_data0.xyz, 0.0), vec4(i_data1.xyz, 0.0), vec4(i_data2.xyz, 0.0), "
				"vec4(i_data0.w, i_data1.w, i_data2.w, 1.0));\n";
		if (key.instanced == 3)
		{
			// its place is made above
		}
		else if (key.instanced == 2)
		{
			// TheSuperHackers @feature tedovichka 16/11/2026 A shadow volume (DX8Modern::KIND_SHADOW_VOLUME): the mesh is
			// a quad for each edge of the shadow geometry, and a vertex goes away from the light by the instance's
			// factor when the light sees its polygon or does not, as its mode says: the quad of an edge of the
			// silhouette opens, the others have no area. As W3DVolumetricShadow::buildSilhouette and constructVolume
			// make it, in the space of the mesh: the light comes from the camera's space through the world-view
			// matrix of the instance, a turn and one scale.
			s += "\tvec3 lightRel = i_data3.xyz - worldView[3].xyz;\n";
			s += "\tfloat scale2 = dot(worldView[0].xyz, worldView[0].xyz);\n";
			s += "\tvec3 lightObject = vec3(dot(worldView[0].xyz, lightRel), dot(worldView[1].xyz, lightRel), dot(worldView[2].xyz, lightRel)) / scale2;\n";
			s += "\tvec3 objectPosition = a_position.xyz;\n";
			s += "\tif (a_tex0.y > 0.5) {\n";
			s += "\t\tbool seen = dot(a_normal, lightObject) > a_tex0.x;\n";
			s += "\t\tif ((a_tex0.y < 1.5) != seen) objectPosition += (objectPosition - lightObject) * i_data3.w;\n";
			s += "\t}\n";
			s += "\tvec4 viewPosition = worldView * vec4(objectPosition, 1.0);\n";
		}
		else
			s += format("\tvec4 viewPosition = %s * vec4(a_position.xyz, 1.0);\n", worldView);
		s += "\tvec4 clip = u_projection * viewPosition;\n";
		// z from 0..w to -w..w; the first row of the framebuffer is the top; the half pixel of Direct3D.
		s += "\tclip.z = clip.z * 2.0 - clip.w;\n";
		s += "\tclip.y = -clip.y;\n";
		s += "\tclip.xy += clip.w * u_pixelOffset;\n";
		s += "\tgl_Position = clip;\n";
		if (key.hasNormal && key.instanced == 3)
		{
			s += "\tvec3 viewNormal = mat3(u_view) * vec3(dot(bone0.xyz, a_normal), dot(bone1.xyz, a_normal), dot(bone2.xyz, a_normal));\n";
			s += "\tviewNormal = dot(viewNormal, viewNormal) > 0.0 ? normalize(viewNormal) : viewNormal;\n";
		}
		else if (key.hasNormal && key.instanced != 2)
		{
			s += format("\tvec3 viewNormal = mat3(%s) * a_normal;\n", worldView);
			s += "\tviewNormal = dot(viewNormal, viewNormal) > 0.0 ? normalize(viewNormal) : viewNormal;\n";
		}
		else
			s += "\tvec3 viewNormal = vec3(0.0);\n";
	}

	// The colors: lit by the lights, or those of the vertices.
	if (key.lighting && !key.rhw)
	{
		s += "\tvec4 mDiffuse = " + materialColor(key, key.diffuseSource, format("u_material[%d]", MATERIAL_DIFFUSE).c_str()) + ";\n";
		s += "\tvec4 mAmbient = " + materialColor(key, key.ambientSource, format("u_material[%d]", MATERIAL_AMBIENT).c_str()) + ";\n";
		s += "\tvec4 mSpecular = " + materialColor(key, key.specularSource, format("u_material[%d]", MATERIAL_SPECULAR).c_str()) + ";\n";
		s += "\tvec4 mEmissive = " + materialColor(key, key.emissiveSource, format("u_material[%d]", MATERIAL_EMISSIVE).c_str()) + ";\n";
		if (key.instanced)
		{
			// The lights of the instance's set, as the uniforms have those of Direct3D: a light with no range is a
			// directional one, whose vector is the direction to it; else a point light at its vector, which fades
			// by 1 / (1 + a1 d + a2 d d). The first light alone has a specular color, white.
			s += "\tint setIndex = int(i_data3.x);\n";
			s += format("\tivec2 setAt = ivec2((setIndex %% %d) * %d, setIndex / %d);\n", LIGHT_SETS_PER_ROW, LIGHT_SET_TEXELS, LIGHT_SETS_PER_ROW);
			s += "\tvec4 setHead = texelFetch(u_lightSets, setAt, 0);\n";
			s += "\tvec3 litDiffuse = mEmissive.rgb + mAmbient.rgb * setHead.rgb;\n";
			s += "\tvec3 litSpecular = vec3(0.0);\n";
			s += "\tvec3 toEye = -normalize(viewPosition.xyz);\n";
			s += "\tint lightCount = int(setHead.w);\n";
			s += format("\tfor (int i = 0; i < %d; ++i) {\n", MAX_LIGHTS);
			s += "\t\tif (i >= lightCount) break;\n";
			s += "\t\tvec4 lDiffuse = texelFetch(u_lightSets, setAt + ivec2(1 + i * 3, 0), 0);\n";
			s += "\t\tvec4 lVector = texelFetch(u_lightSets, setAt + ivec2(2 + i * 3, 0), 0);\n";
			s += "\t\tvec4 lAmbient = texelFetch(u_lightSets, setAt + ivec2(3 + i * 3, 0), 0);\n";
			s += "\t\tvec3 L;\n\t\tfloat attenuation = 1.0;\n";
			s += "\t\tif (lVector.w == 0.0) {\n";
			s += "\t\t\tL = mat3(u_view) * lVector.xyz;\n";
			s += "\t\t\tL = dot(L, L) > 0.0 ? normalize(L) : L;\n";
			s += "\t\t} else {\n";
			s += "\t\t\tvec3 toLight = (u_view * vec4(lVector.xyz, 1.0)).xyz - viewPosition.xyz;\n";
			s += "\t\t\tfloat d = length(toLight);\n";
			s += "\t\t\tL = d > 0.0 ? toLight / d : vec3(0.0, 0.0, 1.0);\n";
			s += "\t\t\tattenuation = d > lVector.w ? 0.0 : 1.0 / max(1.0 + lDiffuse.w * d + lAmbient.w * d * d, 1e-6);\n";
			s += "\t\t}\n";
			s += "\t\tfloat NdotL = max(dot(viewNormal, L), 0.0);\n";
			s += "\t\tlitDiffuse += attenuation * (mAmbient.rgb * lAmbient.rgb + mDiffuse.rgb * lDiffuse.rgb * NdotL);\n";
			if (key.specularEnable)
			{
				s += "\t\tif (i == 0 && NdotL > 0.0) {\n";
				s += "\t\t\tvec3 H = normalize(L + toEye);\n";
				s += format("\t\t\tlitSpecular += attenuation * mSpecular.rgb * pow(max(dot(viewNormal, H), 0.0), max(u_material[%d].x, 1e-4));\n", MATERIAL_POWER);
				s += "\t\t}\n";
			}
			s += "\t}\n";
		}
		else
		{
		s += "\tvec3 litDiffuse = mEmissive.rgb + mAmbient.rgb * u_ambient.rgb;\n";
		s += "\tvec3 litSpecular = vec3(0.0);\n";
		s += "\tvec3 toEye = -normalize(viewPosition.xyz);\n";
		}
		for (int i = 0; i < MAX_LIGHTS && !key.instanced; ++i)
		{
			const uint8_t type = key.lightType[i];
			if (type == 0)
				continue;
			s += "\t{\n";
			if (type == D3DLIGHT_DIRECTIONAL)
			{
				s += format("\t\tvec3 L = -u_lighting[%d].xyz;\n", lightingVector(i, LIGHT_DIRECTION));
				s += "\t\tfloat attenuation = 1.0;\n";
			}
			else
			{
				s += format("\t\tvec3 toLight = u_lighting[%d].xyz - viewPosition.xyz;\n", lightingVector(i, LIGHT_POSITION));
				s += "\t\tfloat d = length(toLight);\n";
				s += "\t\tvec3 L = d > 0.0 ? toLight / d : vec3(0.0, 0.0, 1.0);\n";
				s += format("\t\tvec4 att = u_lighting[%d];\n", lightingVector(i, LIGHT_ATTENUATION));
				s += "\t\tfloat attenuation = d > att.x ? 0.0 : 1.0 / max(att.y + att.z * d + att.w * d * d, 1e-6);\n";
				if (type == D3DLIGHT_SPOT)
				{
					s += format("\t\tvec4 spot = u_lighting[%d];\n", lightingVector(i, LIGHT_SPOT));
					s += format("\t\tfloat rho = dot(-L, u_lighting[%d].xyz);\n", lightingVector(i, LIGHT_DIRECTION));
					s += "\t\tfloat cone = rho > spot.x ? 1.0 : (rho <= spot.y ? 0.0 : pow(max((rho - spot.y) / max(spot.x - spot.y, 1e-6), 0.0), spot.z));\n";
					s += "\t\tattenuation *= cone;\n";
				}
			}
			s += "\t\tfloat NdotL = max(dot(viewNormal, L), 0.0);\n";
			s += format("\t\tlitDiffuse += attenuation * (mAmbient.rgb * u_lighting[%d].rgb + mDiffuse.rgb * u_lighting[%d].rgb * NdotL);\n",
				lightingVector(i, LIGHT_AMBIENT), lightingVector(i, LIGHT_DIFFUSE));
			if (key.specularEnable)
			{
				s += "\t\tvec3 H = normalize(L + toEye);\n";
				s += format("\t\tif (NdotL > 0.0) litSpecular += attenuation * mSpecular.rgb * u_lighting[%d].rgb * pow(max(dot(viewNormal, H), 0.0), max(u_material[%d].x, 1e-4));\n",
					lightingVector(i, LIGHT_SPECULAR), MATERIAL_POWER);
			}
			s += "\t}\n";
		}
		s += "\tv_diffuse = clamp(vec4(litDiffuse, mDiffuse.a), 0.0, 1.0);\n";
		s += "\tv_specular = vec4(clamp(litSpecular, 0.0, 1.0), specularIn.a);\n";
	}
	else
	{
		s += "\tv_diffuse = diffuseIn;\n";
		s += "\tv_specular = specularIn;\n";
	}

	// The fog factor: 1 is no fog.
	switch (key.fogMode)
	{
	case FOG_LINEAR:
	case FOG_EXP:
	case FOG_EXP2:
		s += key.rangeFog ? "\tfloat fogDistance = length(viewPosition.xyz);\n" : "\tfloat fogDistance = abs(viewPosition.z);\n";
		if (key.fogMode == FOG_LINEAR)
			s += "\tv_fog = clamp((u_fogParams.y - fogDistance) * u_fogParams.w, 0.0, 1.0);\n";
		else if (key.fogMode == FOG_EXP)
			s += "\tv_fog = clamp(exp(-u_fogParams.z * fogDistance), 0.0, 1.0);\n";
		else
			s += "\tv_fog = clamp(exp(-(u_fogParams.z * fogDistance) * (u_fogParams.z * fogDistance)), 0.0, 1.0);\n";
		break;
	case FOG_SPECULAR_ALPHA:
		s += "\tv_fog = specularIn.a;\n";
		break;
	default:
		s += "\tv_fog = 1.0;\n";
		break;
	}

	// The texture coordinates of each stage. Direct3D pads a set of n coordinates with 1 in the one
	// after them, so that the next row of the texture matrix is the translation.
	for (int i = 0; i < key.stageCount; ++i)
	{
		const Stage& stage = key.stages[i];
		std::string input;
		switch (stage.texgen)
		{
		case TEXGEN_CAMERA_NORMAL:
			input = "vec4(viewNormal, 1.0)";
			break;
		case TEXGEN_CAMERA_POSITION:
			input = "vec4(viewPosition.xyz, 1.0)";
			break;
		case TEXGEN_CAMERA_REFLECTION:
			input = "vec4(reflect(normalize(viewPosition.xyz), viewNormal), 1.0)";
			break;
		default:
		{
			const int set = stage.texcoordIndex;
			const int size = set < key.texcoordCount ? key.texcoordSize[set] : 0;
			switch (size)
			{
			case 1: input = format("vec4(a_tex%d.x, 1.0, 0.0, 0.0)", set); break;
			case 2: input = format("vec4(a_tex%d.xy, 1.0, 0.0)", set); break;
			case 3: input = format("vec4(a_tex%d.xyz, 1.0)", set); break;
			case 4: input = format("a_tex%d", set); break;
			default: input = "vec4(0.0, 0.0, 0.0, 1.0)"; break;
			}
			break;
		}
		}
		if (stage.transformCount != 0)
			s += format("\tv_tex%d = u_texMatrix[%d] * %s;\n", i, i, input.c_str());
		else
			s += format("\tv_tex%d = %s;\n", i, input.c_str());
		// A rigid instance may have an offset of its own for the first stage (DX8Modern::Instance::uv, the scroll of
		// a tank's tread): what the texture matrix had for the one mesh of a draw of Direct3D.
		if (i == 0 && key.instanced == 1 && stage.transformCount != 0 && stage.texgen == TEXGEN_PASSTHRU)
			s += "\tv_tex0.xy += i_data3.zw;\n";
	}
	if (key.sprites)
		s += key.texcoordCount > 1 ? "\tv_sprite = a_tex1.xy;\n" : "\tv_sprite = vec2(0.0);\n";
	s += "}\n";
	return s;
}

// ----------------------------------------------------------------------------------------------
// The fragment shader
// ----------------------------------------------------------------------------------------------

std::string argument(const Key& key, int stageIndex, uint8_t arg, bool alpha)
{
	std::string base;
	switch (arg & D3DTA_SELECTMASK)
	{
	case D3DTA_DIFFUSE: base = "diffuse"; break;
	case D3DTA_CURRENT: base = stageIndex == 0 ? "diffuse" : "current"; break;
	case D3DTA_TEXTURE: base = format("tex%d", stageIndex); break;
	case D3DTA_TFACTOR: base = "u_textureFactor"; break;
	case D3DTA_SPECULAR: base = "specular"; break;
	case D3DTA_TEMP: base = "temp"; break;
	default: base = "diffuse"; break;
	}
	std::string value;
	if (alpha)
		value = base + ".a";
	else if (arg & D3DTA_ALPHAREPLICATE)
		value = "vec3(" + base + ".a)";
	else
		value = base + ".rgb";
	if (arg & D3DTA_COMPLEMENT)
		value = alpha ? "(1.0 - " + value + ")" : "(vec3(1.0) - " + value + ")";
	return value;
}

// The operation of a stage on its arguments, of the color (vec3) or the alpha (float).
std::string operation(const Key& key, int i, uint8_t op, uint8_t arg0, uint8_t arg1, uint8_t arg2, bool alpha)
{
	const std::string a1 = argument(key, i, arg1, alpha);
	const std::string a2 = argument(key, i, arg2, alpha);
	const std::string a0 = argument(key, i, arg0, alpha);
	const std::string one = alpha ? "1.0" : "vec3(1.0)";
	const std::string half = alpha ? "0.5" : "vec3(0.5)";
	const std::string current = i == 0 ? "diffuse" : "current";
	const std::string tex = format("tex%d", i);
	switch (op)
	{
	case D3DTOP_SELECTARG1: return a1;
	case D3DTOP_SELECTARG2: return a2;
	case D3DTOP_MODULATE: return a1 + " * " + a2;
	case D3DTOP_MODULATE2X: return a1 + " * " + a2 + " * 2.0";
	case D3DTOP_MODULATE4X: return a1 + " * " + a2 + " * 4.0";
	case D3DTOP_ADD: return a1 + " + " + a2;
	case D3DTOP_ADDSIGNED: return a1 + " + " + a2 + " - " + half;
	case D3DTOP_ADDSIGNED2X: return "(" + a1 + " + " + a2 + " - " + half + ") * 2.0";
	case D3DTOP_SUBTRACT: return a1 + " - " + a2;
	case D3DTOP_ADDSMOOTH: return a1 + " + " + a2 + " - " + a1 + " * " + a2;
	case D3DTOP_BLENDDIFFUSEALPHA: return "mix(" + a2 + ", " + a1 + ", diffuse.a)";
	case D3DTOP_BLENDTEXTUREALPHA: return "mix(" + a2 + ", " + a1 + ", " + tex + ".a)";
	case D3DTOP_BLENDFACTORALPHA: return "mix(" + a2 + ", " + a1 + ", u_textureFactor.a)";
	case D3DTOP_BLENDTEXTUREALPHAPM: return a1 + " + " + a2 + " * (1.0 - " + tex + ".a)";
	case D3DTOP_BLENDCURRENTALPHA: return "mix(" + a2 + ", " + a1 + ", " + current + ".a)";
	case D3DTOP_PREMODULATE: return a1;
	case D3DTOP_MODULATEALPHA_ADDCOLOR:
		return alpha ? a1 : argument(key, i, arg1, false) + " + " + argument(key, i, arg1 | D3DTA_ALPHAREPLICATE, false) + " * " + a2;
	case D3DTOP_MODULATECOLOR_ADDALPHA:
		return alpha ? a1 : a1 + " * " + a2 + " + " + argument(key, i, arg1 | D3DTA_ALPHAREPLICATE, false);
	case D3DTOP_MODULATEINVALPHA_ADDCOLOR:
		return alpha ? a1 : "(vec3(1.0) - " + argument(key, i, arg1 | D3DTA_ALPHAREPLICATE, false) + ") * " + a2 + " + " + a1;
	case D3DTOP_MODULATEINVCOLOR_ADDALPHA:
		return alpha ? a1 : "(vec3(1.0) - " + a1 + ") * " + a2 + " + " + argument(key, i, arg1 | D3DTA_ALPHAREPLICATE, false);
	case D3DTOP_DOTPRODUCT3:
	{
		const std::string c1 = argument(key, i, arg1, false);
		const std::string c2 = argument(key, i, arg2, false);
		const std::string dot = "clamp(dot(" + c1 + " - vec3(0.5), " + c2 + " - vec3(0.5)) * 4.0, 0.0, 1.0)";
		return alpha ? dot : "vec3(" + dot + ")";
	}
	case D3DTOP_MULTIPLYADD: return a0 + " + " + a1 + " * " + a2;
	case D3DTOP_LERP: return "mix(" + a2 + ", " + a1 + ", " + a0 + ")";
	default: return a1; // the bump maps, which the device reports it does not have
	}
}

std::string fragmentShader(const Key& key)
{
#if RTS_ANDROID
	// TheSuperHackers @performance tedovichka 15/11/2026 The colors in half floats, which a Mali of Android computes at twice
	// the rate of full ones and which hold 8 bits of a color and the alpha test's 0..255 exactly; the coordinates of the
	// textures stay full, for the texels of large textures.
	std::string s = "#version 300 es\nprecision mediump float;\n";
	s += "in vec4 v_diffuse;\nin vec4 v_specular;\nin float v_fog;\n";
	for (int i = 0; i < key.stageCount; ++i)
	{
		s += format("in highp vec4 v_tex%d;\n", i);
#else
	std::string s = "#version 300 es\nprecision highp float;\n";
	s += "in vec4 v_diffuse;\nin vec4 v_specular;\nin float v_fog;\n";
	for (int i = 0; i < key.stageCount; ++i)
	{
		s += format("in vec4 v_tex%d;\n", i);
#endif
		if (key.stages[i].textured && !(key.sprites && i == 0))
			s += format("uniform sampler2D u_texture%d;\n", i);
	}
	if (key.sprites)
	{
		s += "flat in vec2 v_sprite;\n";
		for (int i = 0; i < SPRITE_TEXTURES; ++i)
			s += format("uniform sampler2D u_sprite%d;\n", i);
	}
	s += "uniform vec4 u_textureFactor;\nuniform float u_alphaRef;\nuniform vec4 u_fogColor;\n";
	s += "out vec4 o_color;\n";
	s += "void main() {\n";
	s += "\tvec4 diffuse = v_diffuse;\n\tvec4 specular = v_specular;\n";
	s += "\tvec4 current = diffuse;\n\tvec4 temp = vec4(0.0);\n";
	for (int i = 0; i < key.stageCount; ++i)
	{
		const Stage& stage = key.stages[i];
		if (stage.colorOp == D3DTOP_DISABLE)
			break;
		if (stage.textured)
		{
			std::string uv = format("v_tex%d.xy", i);
			if (stage.projected)
			{
				static const char* last[5] = { "w", "x", "y", "z", "w" };
				uv = format("(v_tex%d.xy / v_tex%d.%s)", i, i, last[stage.transformCount > 4 ? 4 : stage.transformCount]);
			}
			if (key.sprites && i == 0)
			{
				// The texture of the vertex's slot. The derivatives are taken where every fragment takes them: within
				// the branches they would not be defined.
				s += format("\tvec2 spriteUv = %s;\n\tvec2 spriteDx = dFdx(spriteUv);\n\tvec2 spriteDy = dFdy(spriteUv);\n", uv.c_str());
				s += "\tvec4 tex0;\n\tswitch (int(v_sprite.x + 0.5)) {\n";
				for (int t = 0; t < SPRITE_TEXTURES; ++t)
					s += format("\t%s tex0 = textureGrad(u_sprite%d, spriteUv, spriteDx, spriteDy); break;\n",
						t + 1 < SPRITE_TEXTURES ? format("case %d:", t).c_str() : "default:", t);
				s += "\t}\n";
			}
			else
				s += format("\tvec4 tex%d = texture(u_texture%d, %s);\n", i, i, uv.c_str());
		}
		else
		{
			// Direct3D samples black from a stage without a texture.
			s += format("\tvec4 tex%d = vec4(0.0, 0.0, 0.0, 1.0);\n", i);
		}
		const std::string color = operation(key, i, stage.colorOp, stage.colorArg0, stage.colorArg1, stage.colorArg2, false);
		std::string alpha;
		if (stage.colorOp == D3DTOP_DOTPRODUCT3)
			alpha = operation(key, i, stage.colorOp, stage.colorArg0, stage.colorArg1, stage.colorArg2, true);
		else if (stage.alphaOp == D3DTOP_DISABLE)
			alpha = i == 0 ? "diffuse.a" : "current.a";
		else
			alpha = operation(key, i, stage.alphaOp, stage.alphaArg0, stage.alphaArg1, stage.alphaArg2, true);
		s += format("\t%s = vec4(clamp(%s, 0.0, 1.0), clamp(%s, 0.0, 1.0));\n", stage.resultTemp ? "temp" : "current", color.c_str(), alpha.c_str());
	}
	if (key.specularEnable)
		s += "\tcurrent.rgb = clamp(current.rgb + specular.rgb, 0.0, 1.0);\n";
	if (key.alphaFunc != 0 && key.alphaFunc != D3DCMP_ALWAYS)
	{
		// As the hardware compares: alpha and reference in 8 bits.
		s += "\tfloat alpha8 = floor(current.a * 255.0 + 0.5);\n";
		static const char* compare[9] = { "", "false", "alpha8 < u_alphaRef", "alpha8 == u_alphaRef", "alpha8 <= u_alphaRef",
			"alpha8 > u_alphaRef", "alpha8 != u_alphaRef", "alpha8 >= u_alphaRef", "true" };
		s += format("\tif (!(%s)) discard;\n", compare[key.alphaFunc <= 8 ? key.alphaFunc : 8]);
	}
	if (key.fogMode != FOG_NONE)
		s += "\tcurrent.rgb = mix(u_fogColor.rgb, current.rgb, v_fog);\n";
	// A draw of sprites blends one way for all, the color plus what is there times one minus the alpha: an additive
	// sprite leaves with no alpha, an alpha-blended one with its alpha multiplied into its color.
	if (key.sprites)
		s += "\to_color = v_sprite.y < 0.5 ? vec4(current.rgb, 0.0) : vec4(current.rgb * current.a, current.a);\n}\n";
	else
		s += "\to_color = current;\n}\n";
	return s;
}

// ----------------------------------------------------------------------------------------------
// Programs
// ----------------------------------------------------------------------------------------------

GLuint compile(GLenum type, const std::string& source)
{
	GLuint shader = glCreateShader(type);
	const char* text = source.c_str();
	glShaderSource(shader, 1, &text, nullptr);
	glCompileShader(shader);
	GLint ok = 0;
	glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
	if (!ok)
	{
		char log[2048];
		glGetShaderInfoLog(shader, sizeof(log), nullptr, log);
		printf("WebD3D8: a shader of the fixed function does not compile: %s\n%s\n", log, source.c_str());
		theShaderFailures.fetch_add(1, std::memory_order_relaxed);
		glDeleteShader(shader);
		return 0;
	}
	return shader;
}

Program* build(const Key& key)
{
	noteBlackStage(key);
	const GLuint vs = compile(GL_VERTEX_SHADER, vertexShader(key));
	const GLuint fs = compile(GL_FRAGMENT_SHADER, fragmentShader(key));
	if (vs == 0 || fs == 0)
		return nullptr;
	GLuint program = glCreateProgram();
	glAttachShader(program, vs);
	glAttachShader(program, fs);
	glLinkProgram(program);
	glDeleteShader(vs);
	glDeleteShader(fs);
	GLint ok = 0;
	glGetProgramiv(program, GL_LINK_STATUS, &ok);
	if (!ok)
	{
		char log[2048];
		glGetProgramInfoLog(program, sizeof(log), nullptr, log);
		printf("WebD3D8: a program of the fixed function does not link: %s\n", log);
		theShaderFailures.fetch_add(1, std::memory_order_relaxed);
		glDeleteProgram(program);
		return nullptr;
	}

	Program* p = new Program;
	p->key = key;
	p->program = program;
	for (int g = 0; g < GROUP_COUNT; ++g)
		p->generation[g] = 0xFFFFFFFF;
	p->worldView = glGetUniformLocation(program, "u_worldView");
	p->view = glGetUniformLocation(program, "u_view");
	p->projection = glGetUniformLocation(program, "u_projection");
	for (int i = 0; i < MAX_STAGES; ++i)
		p->texMatrix[i] = glGetUniformLocation(program, format("u_texMatrix[%d]", i).c_str());
	p->viewport = glGetUniformLocation(program, "u_viewport");
	p->pixelOffset = glGetUniformLocation(program, "u_pixelOffset");
	p->material = glGetUniformLocation(program, "u_material");
	p->lighting = glGetUniformLocation(program, "u_lighting");
#if RTS_ANDROID
	for (int i = 0; i < MAX_LIGHTS; ++i)
	{
		p->lightingAt[i] = glGetUniformLocation(program, format("u_lighting[%d]", lightingVector(i, LIGHT_DIFFUSE)).c_str());
		p->lightGeneration[i] = 0xFFFFFFFF;
	}
#endif
	p->ambient = glGetUniformLocation(program, "u_ambient");
	int lights = 0;
	for (int i = 0; i < MAX_LIGHTS; ++i)
	{
		if (key.lightType[i] != 0)
			lights = i + 1;
	}
	p->lightingVectors = lights * LIGHT_VECTORS;
	p->fogParams = glGetUniformLocation(program, "u_fogParams");
	p->textureFactor = glGetUniformLocation(program, "u_textureFactor");
	p->alphaRef = glGetUniformLocation(program, "u_alphaRef");
	p->fogColor = glGetUniformLocation(program, "u_fogColor");

	// The texture of stage i is on unit i.
	glUseProgram(program);
	for (int i = 0; i < key.stageCount; ++i)
	{
		const GLint sampler = glGetUniformLocation(program, format("u_texture%d", i).c_str());
		if (sampler >= 0)
			glUniform1i(sampler, i);
	}
	// The textures of a draw of sprites are on the units from 0.
	for (int i = 0; key.sprites && i < SPRITE_TEXTURES; ++i)
	{
		const GLint sampler = glGetUniformLocation(program, format("u_sprite%d", i).c_str());
		if (sampler >= 0)
			glUniform1i(sampler, i);
	}
	// The light sets of an instanced draw are on a unit of their own, and the bones of a draw of skins.
	const GLint lightSets = glGetUniformLocation(program, "u_lightSets");
	if (lightSets >= 0)
		glUniform1i(lightSets, LIGHT_SET_UNIT);
	const GLint bones = glGetUniformLocation(program, "u_bones");
	if (bones >= 0)
		glUniform1i(bones, BONE_UNIT);
	return p;
}

struct KeyHash
{
	size_t operator()(const Key& key) const { return (size_t)key.hash(); }
};

std::unordered_map<Key, Program*, KeyHash> thePrograms;

} // namespace

void noteBlackStage(const Key& key)
{
	for (int i = 1; i < key.stageCount; ++i)
	{
		const Stage& stage = key.stages[i];
		if (stage.textured || stage.colorOp == D3DTOP_DISABLE)
			continue;
		const bool first = (stage.colorArg1 & D3DTA_SELECTMASK) == D3DTA_TEXTURE && stage.colorOp != D3DTOP_SELECTARG2;
		const bool second = (stage.colorArg2 & D3DTA_SELECTMASK) == D3DTA_TEXTURE && stage.colorOp != D3DTOP_SELECTARG1;
		if (first || second)
			printf("WebD3D8: draws with stage %d on and no texture for it, their color is black (operation %d, %s%s)\n", i, (int)stage.colorOp,
				key.sprites ? "sprites" : "no sprites", key.alphaFunc ? ", alpha test" : "");
	}
}

Program* getProgram(const Key& key)
{
	auto found = thePrograms.find(key);
	if (found != thePrograms.end())
		return found->second;
	Program* program = nullptr;
	{
		WebFrameTimer timer(theFrameCosts.programs);
		program = build(key);
	}
	thePrograms[key] = program;
	if (thePrograms.size() % 50 == 0)
		printf("WebD3D8: %d programs of the fixed function\n", (int)thePrograms.size());
	return program;
}

} // namespace WebFF
