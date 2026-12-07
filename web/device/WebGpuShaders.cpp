// The fixed function pipeline of Direct3D 8 as WGSL, for the device on WebGPU (WebGpuDevice.cpp): the
// shaders of WebFixedFunction.cpp, from the same keys. WebGPU has the conventions of Direct3D that GL has
// not: clip space z runs from 0 to w, and the first row of a framebuffer is the top of the picture, so
// nothing is turned over. Pixel centers of Direct3D lie on whole coordinates, those of WebGPU half a
// pixel further: the vertices move by half a pixel. Matrices multiply row vectors in Direct3D; WGSL
// takes the bytes of a matrix as columns, which is the same product.
//
// The uniforms are two blocks, which the device writes into its ring (struct GpuDraw and GpuLighting):
// what changes with each draw, and the material, the lights and the fog. The textures of the stages are
// in group 1, the texture of stage i at binding 2i and its sampler at 2i + 1.
#include "WebFixedFunction.h"

#include <d3d8.h>

#include <cstdarg>
#include <cstdio>
#include <string>

namespace WebFF
{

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

// TheSuperHackers @performance tedovichka 10/11/2026 What changes with each object (the world-view matrix, the ambient
// light, the material) is a record of the storage of the frame that the vertex shader finds by its instance, 160 bytes a
// draw: in the blocks of uniforms it took 512 and 768 bytes at offsets of 256, 9.7 MB a frame of bench-gfx-p17-v2.
const char* UNIFORMS =
	"struct Draw {\n"
	"\tprojection: mat4x4f,\n"
	"\ttexMatrix: array<mat4x4f, 4>,\n"
	"\tviewport: vec4f,\n"
	"\tpixelOffset: vec4f,\n"
	"\ttextureFactor: vec4f,\n"
	"\tfogColor: vec4f,\n"
	"\talphaRef: vec4f,\n"
	"};\n"
	"struct Lighting {\n"
	"\tlightDiffuse: array<vec4f, 4>,\n"
	"\tlightSpecular: array<vec4f, 4>,\n"
	"\tlightAmbient: array<vec4f, 4>,\n"
	"\tlightPosition: array<vec4f, 4>,\n"
	"\tlightDirection: array<vec4f, 4>,\n"
	"\tlightAttenuation: array<vec4f, 4>,\n"
	"\tlightSpot: array<vec4f, 4>,\n"
	"\tfogParams: vec4f,\n"
	"};\n"
	"struct PerDraw {\n"
	"\tworldView: mat4x4f,\n"
	"\tambient: vec4f,\n"
	"\tmatDiffuse: vec4f,\n"
	"\tmatAmbient: vec4f,\n"
	"\tmatSpecular: vec4f,\n"
	"\tmatEmissive: vec4f,\n"
	"\tmatPower: vec4f,\n"
	"};\n"
	"@group(0) @binding(0) var<uniform> u: Draw;\n"
	"@group(0) @binding(1) var<uniform> lit: Lighting;\n"
	"@group(0) @binding(2) var<storage, read> draws: array<PerDraw>;\n";

// TheSuperHackers @feature tedovichka 16/11/2026 The modern renderer (dx8modern.h), an instanced draw: each instance
// is a record of a storage of its own, which the vertex shader finds by its instance. It has the world-view matrix of
// the instance (the rows 1 to 3 of Direct3D's in the xyz of three vectors, the row 4 in their w), the index of its
// light set of the frame's table, and the index of the record of its draw in draws, which has the material and, as
// the world-view matrix of that record, the view matrix: the lights of a set are in the space of the world. The last
// two words are the first bone of a skin, or the offset of a rigid mesh's first texture coordinates, two floats.
const char* INSTANCES =
	"struct Instance {\n"
	"\tworld0: vec4f,\n"
	"\tworld1: vec4f,\n"
	"\tworld2: vec4f,\n"
	"\tmisc: vec4u,\n"
	"};\n"
	"struct Light {\n"
	"\tdiffuse: vec4f,\n"	// and the linear factor of its fading in w
	"\tvector: vec4f,\n"	// the direction to it, or its position with its range in w
	"\tambient: vec4f,\n"	// and the quadratic factor in w
	"};\n"
	"struct LightSet {\n"
	"\tambient: vec4f,\n"	// and the count of its lights in w
	"\tlights: array<Light, 4>,\n"
	"};\n"
	"@group(0) @binding(3) var<storage, read> instances: array<Instance>;\n"
	"@group(0) @binding(4) var<storage, read> lightSets: array<LightSet>;\n";

// The instances of shadow volumes (DX8Modern::KIND_SHADOW_VOLUME): the world-view matrix as above, then the light in the
// camera's space and the factor of the extrusion.
const char* VOLUME_INSTANCES =
	"struct Instance {\n"
	"\tworld0: vec4f,\n"
	"\tworld1: vec4f,\n"
	"\tworld2: vec4f,\n"
	"\tmisc: vec4f,\n"
	"};\n"
	"@group(0) @binding(3) var<storage, read> instances: array<Instance>;\n";

// The bones of the frame for the skins (DX8Modern::KIND_SKINNED): the rows of the Matrix3D of each, as three vectors.
const char* BONES =
	"@group(0) @binding(5) var<storage, read> bones: array<mat3x4f>;\n";

// ----------------------------------------------------------------------------------------------
// The vertex shader
// ----------------------------------------------------------------------------------------------

std::string materialColor(uint8_t source, const char* material)
{
	if (source == D3DMCS_COLOR1)
		return "diffuseIn";
	if (source == D3DMCS_COLOR2)
		return "specularIn";
	return material;
}

const char* texcoordType(int size)
{
	switch (size)
	{
	case 1: return "f32";
	case 2: return "vec2f";
	case 3: return "vec3f";
	default: return "vec4f";
	}
}

std::string vertexShader(const Key& key)
{
	std::string s = "struct VertexIn {\n";
	s += format("\t@location(%d) position: %s,\n", ATTR_POSITION, key.rhw ? "vec4f" : "vec3f");
	if (key.hasNormal)
		s += format("\t@location(%d) normal: vec3f,\n", ATTR_NORMAL);
	if (key.hasDiffuse)
		s += format("\t@location(%d) diffuse: vec4f,\n", ATTR_DIFFUSE);
	if (key.hasSpecular)
		s += format("\t@location(%d) specular: vec4f,\n", ATTR_SPECULAR);
	for (int i = 0; i < key.texcoordCount; ++i)
		s += format("\t@location(%d) tex%d: %s,\n", ATTR_TEXCOORD0 + i, i, texcoordType(key.texcoordSize[i]));
	if (key.instanced == 3)
		s += format("\t@location(%d) blend: vec4u,\n", ATTR_BLEND);
	s += "};\n";

	s += "@vertex fn vs(in: VertexIn, @builtin(instance_index) drawIndex: u32) -> VertexOut {\n";
	s += "\tvar out: VertexOut;\n";
	if (key.instanced)
	{
		s += "\tlet inst = instances[drawIndex];\n";
		if (key.instanced != 2)
			s += "\tlet d = draws[inst.misc.y];\n";
		if (key.instanced == 3)
		{
			// A skin: see the GLSL of WebFixedFunction.cpp. The record of the draw has the view matrix.
			s += "\tlet bone = bones[inst.misc.z + in.blend.x + in.blend.y * 256u];\n";
			s += "\tlet restPosition = vec4f(in.position, 1.0);\n";
			s += "\tlet skinPosition = d.worldView * vec4f(dot(bone[0], restPosition), dot(bone[1], restPosition), dot(bone[2], restPosition), 1.0);\n";
		}
		// The same product as with the matrix of the record, from a matrix of the same numbers: an instanced draw
		// and a draw of Direct3D of one mesh give a vertex the same place.
		s += "\tlet worldView = mat4x4f(vec4f(inst.world0.xyz, 0.0), vec4f(inst.world1.xyz, 0.0), "
			"vec4f(inst.world2.xyz, 0.0), vec4f(inst.world0.w, inst.world1.w, inst.world2.w, 1.0));\n";
	}
	else
	{
		s += "\tlet d = draws[drawIndex];\n";
	}
	// The world-view matrix: that of the record, or that of the instance.
	const char* worldView = key.instanced ? "worldView" : "d.worldView";
	// D3DCOLOR is BGRA in memory.
	s += key.hasDiffuse ? "\tlet diffuseIn = in.diffuse.zyxw;\n" : "\tlet diffuseIn = vec4f(1.0);\n";
	s += key.hasSpecular ? "\tlet specularIn = in.specular.zyxw;\n" : "\tlet specularIn = vec4f(0.0);\n";

	if (key.rhw)
	{
		// Transformed vertices: x, y in pixels of the screen, z the depth, w its reciprocal.
		s += "\tlet w = select(1.0, 1.0 / in.position.w, in.position.w != 0.0);\n";
		s += "\tlet ndc = vec2f((in.position.x + 0.5 - u.viewport.x) / u.viewport.z * 2.0 - 1.0,\n";
		s += "\t\t1.0 - (in.position.y + 0.5 - u.viewport.y) / u.viewport.w * 2.0);\n";
		s += "\tout.position = vec4f(ndc, in.position.z, 1.0) * w;\n";
		s += "\tlet viewPosition = vec4f(0.0, 0.0, in.position.z, 1.0);\n";
		s += "\tlet viewNormal = vec3f(0.0, 0.0, 1.0);\n";
	}
	else
	{
		if (key.instanced == 3)
			s += "\tlet viewPosition = skinPosition;\n";
		else if (key.instanced == 2)
		{
			// A shadow volume: see the GLSL of WebFixedFunction.cpp.
			s += "\tlet lightRel = inst.misc.xyz - worldView[3].xyz;\n";
			s += "\tlet scale2 = dot(worldView[0].xyz, worldView[0].xyz);\n";
			s += "\tlet lightObject = vec3f(dot(worldView[0].xyz, lightRel), dot(worldView[1].xyz, lightRel), dot(worldView[2].xyz, lightRel)) / scale2;\n";
			s += "\tvar objectPosition = in.position;\n";
			s += "\tif (in.tex0.y > 0.5) {\n";
			s += "\t\tlet seen = dot(in.normal, lightObject) > in.tex0.x;\n";
			s += "\t\tif ((in.tex0.y < 1.5) != seen) { objectPosition += (objectPosition - lightObject) * inst.misc.w; }\n";
			s += "\t}\n";
			s += "\tlet viewPosition = worldView * vec4f(objectPosition, 1.0);\n";
		}
		else
			s += format("\tlet viewPosition = %s * vec4f(in.position, 1.0);\n", worldView);
		s += "\tlet clip = u.projection * viewPosition;\n";
		s += "\tout.position = vec4f(clip.xy + clip.w * u.pixelOffset.xy, clip.zw);\n";
		if (key.hasNormal && key.instanced == 3)
		{
			s += "\tvar viewNormal = mat3x3f(d.worldView[0].xyz, d.worldView[1].xyz, d.worldView[2].xyz) * "
				"vec3f(dot(bone[0].xyz, in.normal), dot(bone[1].xyz, in.normal), dot(bone[2].xyz, in.normal));\n";
			s += "\tviewNormal = select(viewNormal, normalize(viewNormal), dot(viewNormal, viewNormal) > 0.0);\n";
		}
		else if (key.hasNormal && key.instanced != 2)
		{
			s += format("\tvar viewNormal = mat3x3f(%s[0].xyz, %s[1].xyz, %s[2].xyz) * in.normal;\n", worldView, worldView, worldView);
			s += "\tviewNormal = select(viewNormal, normalize(viewNormal), dot(viewNormal, viewNormal) > 0.0);\n";
		}
		else
			s += "\tlet viewNormal = vec3f(0.0);\n";
	}

	// The colors: lit by the lights, or those of the vertices.
	if (key.lighting && !key.rhw)
	{
		s += "\tlet mDiffuse = " + materialColor(key.diffuseSource, "d.matDiffuse") + ";\n";
		s += "\tlet mAmbient = " + materialColor(key.ambientSource, "d.matAmbient") + ";\n";
		s += "\tlet mSpecular = " + materialColor(key.specularSource, "d.matSpecular") + ";\n";
		s += "\tlet mEmissive = " + materialColor(key.emissiveSource, "d.matEmissive") + ";\n";
		if (key.instanced)
		{
			// The lights of the instance's set, as the block of uniforms has those of Direct3D: a light with no range
			// is a directional one, whose vector is the direction to it; else a point light at its vector, which
			// fades by 1 / (1 + a1 d + a2 d d). The first light alone has a specular color, white. The record of the
			// draw has the view matrix.
			s += "\tlet setIndex = inst.misc.x;\n";
			s += "\tlet setHead = lightSets[setIndex].ambient;\n";
			s += "\tvar litDiffuse = mEmissive.rgb + mAmbient.rgb * setHead.rgb;\n";
			s += "\tvar litSpecular = vec3f(0.0);\n";
			s += "\tlet toEye = -normalize(viewPosition.xyz);\n";
			s += "\tlet viewRotation = mat3x3f(d.worldView[0].xyz, d.worldView[1].xyz, d.worldView[2].xyz);\n";
			s += format("\tlet lightCount = min(u32(setHead.w), %du);\n", MAX_LIGHTS);
			s += "\tfor (var i = 0u; i < lightCount; i++) {\n";
			s += "\t\tlet light = lightSets[setIndex].lights[i];\n";
			s += "\t\tvar L: vec3f;\n\t\tvar attenuation = 1.0;\n";
			s += "\t\tif (light.vector.w == 0.0) {\n";
			s += "\t\t\tL = viewRotation * light.vector.xyz;\n";
			s += "\t\t\tL = select(L, normalize(L), dot(L, L) > 0.0);\n";
			s += "\t\t} else {\n";
			s += "\t\t\tlet toLight = (d.worldView * vec4f(light.vector.xyz, 1.0)).xyz - viewPosition.xyz;\n";
			s += "\t\t\tlet dist = length(toLight);\n";
			s += "\t\t\tL = select(vec3f(0.0, 0.0, 1.0), toLight / dist, dist > 0.0);\n";
			s += "\t\t\tattenuation = select(1.0 / max(1.0 + light.diffuse.w * dist + light.ambient.w * dist * dist, 1e-6), 0.0, dist > light.vector.w);\n";
			s += "\t\t}\n";
			s += "\t\tlet NdotL = max(dot(viewNormal, L), 0.0);\n";
			s += "\t\tlitDiffuse += attenuation * (mAmbient.rgb * light.ambient.rgb + mDiffuse.rgb * light.diffuse.rgb * NdotL);\n";
			if (key.specularEnable)
			{
				s += "\t\tif (i == 0u && NdotL > 0.0) {\n";
				s += "\t\t\tlet H = normalize(L + toEye);\n";
				s += "\t\t\tlitSpecular += attenuation * mSpecular.rgb * pow(max(dot(viewNormal, H), 0.0), max(d.matPower.x, 1e-4));\n";
				s += "\t\t}\n";
			}
			s += "\t}\n";
		}
		else
		{
		s += "\tvar litDiffuse = mEmissive.rgb + mAmbient.rgb * d.ambient.rgb;\n";
		s += "\tvar litSpecular = vec3f(0.0);\n";
		s += "\tlet toEye = -normalize(viewPosition.xyz);\n";
		}
		for (int i = 0; i < MAX_LIGHTS && !key.instanced; ++i)
		{
			const uint8_t type = key.lightType[i];
			if (type == 0)
				continue;
			s += "\t{\n";
			if (type == D3DLIGHT_DIRECTIONAL)
			{
				s += format("\t\tlet L = -lit.lightDirection[%d].xyz;\n", i);
				s += "\t\tlet attenuation = 1.0;\n";
			}
			else
			{
				s += format("\t\tlet toLight = lit.lightPosition[%d].xyz - viewPosition.xyz;\n", i);
				s += "\t\tlet dist = length(toLight);\n";
				s += "\t\tlet L = select(vec3f(0.0, 0.0, 1.0), toLight / dist, dist > 0.0);\n";
				s += format("\t\tlet att = lit.lightAttenuation[%d];\n", i);
				s += "\t\tvar attenuation = select(1.0 / max(att.y + att.z * dist + att.w * dist * dist, 1e-6), 0.0, dist > att.x);\n";
				if (type == D3DLIGHT_SPOT)
				{
					s += format("\t\tlet spot = lit.lightSpot[%d];\n", i);
					s += format("\t\tlet rho = dot(-L, lit.lightDirection[%d].xyz);\n", i);
					s += "\t\tlet falloff = pow(max((rho - spot.y) / max(spot.x - spot.y, 1e-6), 0.0), spot.z);\n";
					s += "\t\tattenuation *= select(select(falloff, 0.0, rho <= spot.y), 1.0, rho > spot.x);\n";
				}
			}
			s += "\t\tlet NdotL = max(dot(viewNormal, L), 0.0);\n";
			s += format("\t\tlitDiffuse += attenuation * (mAmbient.rgb * lit.lightAmbient[%d].rgb + mDiffuse.rgb * lit.lightDiffuse[%d].rgb * NdotL);\n", i, i);
			if (key.specularEnable)
			{
				s += "\t\tlet H = normalize(L + toEye);\n";
				s += format("\t\tif (NdotL > 0.0) { litSpecular += attenuation * mSpecular.rgb * lit.lightSpecular[%d].rgb * pow(max(dot(viewNormal, H), 0.0), max(d.matPower.x, 1e-4)); }\n", i);
			}
			s += "\t}\n";
		}
		s += "\tout.diffuse = saturate(vec4f(litDiffuse, mDiffuse.a));\n";
		s += "\tout.specular = vec4f(saturate(litSpecular), specularIn.a);\n";
	}
	else
	{
		s += "\tout.diffuse = diffuseIn;\n";
		s += "\tout.specular = specularIn;\n";
	}

	// The fog factor: 1 is no fog.
	switch (key.fogMode)
	{
	case FOG_LINEAR:
	case FOG_EXP:
	case FOG_EXP2:
		s += key.rangeFog ? "\tlet fogDistance = length(viewPosition.xyz);\n" : "\tlet fogDistance = abs(viewPosition.z);\n";
		if (key.fogMode == FOG_LINEAR)
			s += "\tout.fog = saturate((lit.fogParams.y - fogDistance) * lit.fogParams.w);\n";
		else if (key.fogMode == FOG_EXP)
			s += "\tout.fog = saturate(exp(-lit.fogParams.z * fogDistance));\n";
		else
			s += "\tout.fog = saturate(exp(-(lit.fogParams.z * fogDistance) * (lit.fogParams.z * fogDistance)));\n";
		break;
	case FOG_SPECULAR_ALPHA:
		s += "\tout.fog = specularIn.a;\n";
		break;
	default:
		s += "\tout.fog = 1.0;\n";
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
			input = "vec4f(viewNormal, 1.0)";
			break;
		case TEXGEN_CAMERA_POSITION:
			input = "vec4f(viewPosition.xyz, 1.0)";
			break;
		case TEXGEN_CAMERA_REFLECTION:
			input = "vec4f(reflect(normalize(viewPosition.xyz), viewNormal), 1.0)";
			break;
		default:
		{
			const int set = stage.texcoordIndex;
			const int size = set < key.texcoordCount ? key.texcoordSize[set] : 0;
			switch (size)
			{
			case 1: input = format("vec4f(in.tex%d, 1.0, 0.0, 0.0)", set); break;
			case 2: input = format("vec4f(in.tex%d, 1.0, 0.0)", set); break;
			case 3: input = format("vec4f(in.tex%d, 1.0)", set); break;
			case 4: input = format("in.tex%d", set); break;
			default: input = "vec4f(0.0, 0.0, 0.0, 1.0)"; break;
			}
			break;
		}
		}
		if (stage.transformCount != 0)
			s += format("\tout.tex%d = u.texMatrix[%d] * %s;\n", i, i, input.c_str());
		else
			s += format("\tout.tex%d = %s;\n", i, input.c_str());
		// A rigid instance may have an offset of its own for the first stage: see the GLSL of WebFixedFunction.cpp.
		// It is the last two words of the record, as floats (a skin has its first bone in the first of them).
		if (i == 0 && key.instanced == 1 && stage.transformCount != 0 && stage.texgen == TEXGEN_PASSTHRU)
			s += "\tout.tex0 = vec4f(out.tex0.xy + bitcast<vec2f>(inst.misc.zw), out.tex0.zw);\n";
	}
	// A draw of sprites: the slot of the vertex's texture and its blending, its second texture coordinates.
	if (key.sprites)
		s += key.texcoordCount > 1 && key.texcoordSize[1] == 2 ? "\tout.sprite = in.tex1;\n" : "\tout.sprite = vec2f(0.0);\n";
	s += "\treturn out;\n}\n";
	return s;
}

// ----------------------------------------------------------------------------------------------
// The fragment shader
// ----------------------------------------------------------------------------------------------

std::string argument(int stageIndex, uint8_t arg, bool alpha)
{
	std::string base;
	switch (arg & D3DTA_SELECTMASK)
	{
	case D3DTA_DIFFUSE: base = "diffuse"; break;
	case D3DTA_CURRENT: base = stageIndex == 0 ? "diffuse" : "current"; break;
	case D3DTA_TEXTURE: base = format("tex%d", stageIndex); break;
	case D3DTA_TFACTOR: base = "u.textureFactor"; break;
	case D3DTA_SPECULAR: base = "specular"; break;
	case D3DTA_TEMP: base = "temp"; break;
	default: base = "diffuse"; break;
	}
	std::string value;
	if (alpha)
		value = base + ".a";
	else if (arg & D3DTA_ALPHAREPLICATE)
		value = "vec3f(" + base + ".a)";
	else
		value = base + ".rgb";
	if (arg & D3DTA_COMPLEMENT)
		value = alpha ? "(1.0 - " + value + ")" : "(vec3f(1.0) - " + value + ")";
	return value;
}

// The operation of a stage on its arguments, of the color (vec3f) or the alpha (f32).
std::string operation(int i, uint8_t op, uint8_t arg0, uint8_t arg1, uint8_t arg2, bool alpha)
{
	const std::string a1 = argument(i, arg1, alpha);
	const std::string a2 = argument(i, arg2, alpha);
	const std::string a0 = argument(i, arg0, alpha);
	const std::string half = alpha ? "0.5" : "vec3f(0.5)";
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
	case D3DTOP_BLENDFACTORALPHA: return "mix(" + a2 + ", " + a1 + ", u.textureFactor.a)";
	case D3DTOP_BLENDTEXTUREALPHAPM: return a1 + " + " + a2 + " * (1.0 - " + tex + ".a)";
	case D3DTOP_BLENDCURRENTALPHA: return "mix(" + a2 + ", " + a1 + ", " + current + ".a)";
	case D3DTOP_PREMODULATE: return a1;
	case D3DTOP_MODULATEALPHA_ADDCOLOR:
		return alpha ? a1 : argument(i, arg1, false) + " + " + argument(i, arg1 | D3DTA_ALPHAREPLICATE, false) + " * " + a2;
	case D3DTOP_MODULATECOLOR_ADDALPHA:
		return alpha ? a1 : a1 + " * " + a2 + " + " + argument(i, arg1 | D3DTA_ALPHAREPLICATE, false);
	case D3DTOP_MODULATEINVALPHA_ADDCOLOR:
		return alpha ? a1 : "(vec3f(1.0) - " + argument(i, arg1 | D3DTA_ALPHAREPLICATE, false) + ") * " + a2 + " + " + a1;
	case D3DTOP_MODULATEINVCOLOR_ADDALPHA:
		return alpha ? a1 : "(vec3f(1.0) - " + a1 + ") * " + a2 + " + " + argument(i, arg1 | D3DTA_ALPHAREPLICATE, false);
	case D3DTOP_DOTPRODUCT3:
	{
		const std::string c1 = argument(i, arg1, false);
		const std::string c2 = argument(i, arg2, false);
		const std::string dot = "saturate(dot(" + c1 + " - vec3f(0.5), " + c2 + " - vec3f(0.5)) * 4.0)";
		return alpha ? dot : "vec3f(" + dot + ")";
	}
	case D3DTOP_MULTIPLYADD: return a0 + " + " + a1 + " * " + a2;
	case D3DTOP_LERP: return "mix(" + a2 + ", " + a1 + ", " + a0 + ")";
	default: return a1; // the bump maps, which the device reports it does not have
	}
}

std::string fragmentShader(const Key& key)
{
	std::string s;
	for (int i = 0; i < key.stageCount && !key.sprites; ++i)
	{
		if (key.stages[i].textured)
			s += format("@group(1) @binding(%d) var texture%d: texture_2d<f32>;\n@group(1) @binding(%d) var sampler%d: sampler;\n",
				i * 2, i, i * 2 + 1, i);
	}
	// TheSuperHackers @feature tedovichka 16/11/2026 A draw of sprites (DX8Modern::Device::Draw_Indexed_Sprites): the
	// group of the textures is that of the slots, each with its sampler.
	for (int i = 0; key.sprites && i < SPRITE_TEXTURES; ++i)
		s += format("@group(1) @binding(%d) var sprite%d: texture_2d<f32>;\n@group(1) @binding(%d) var spriteSampler%d: sampler;\n",
			i * 2, i, i * 2 + 1, i);
	s += "@fragment fn fs(in: VertexOut) -> @location(0) vec4f {\n";
	s += "\tlet diffuse = in.diffuse;\n\tlet specular = in.specular;\n";
	s += "\tvar current = diffuse;\n\tvar temp = vec4f(0.0);\n";
	// The textures are all sampled first, where the control flow is uniform, as WGSL requires.
	for (int i = 0; i < key.stageCount; ++i)
	{
		const Stage& stage = key.stages[i];
		if (stage.colorOp == D3DTOP_DISABLE)
			break;
		if (stage.textured)
		{
			std::string uv = format("in.tex%d.xy", i);
			if (stage.projected)
			{
				static const char* last[5] = { "w", "x", "y", "z", "w" };
				uv = format("(in.tex%d.xy / in.tex%d.%s)", i, i, last[stage.transformCount > 4 ? 4 : stage.transformCount]);
			}
			if (key.sprites && i == 0)
			{
				// The texture of the vertex's slot, with derivatives taken where the control flow is uniform.
				s += format("\tlet spriteUv = %s;\n\tlet spriteDx = dpdx(spriteUv);\n\tlet spriteDy = dpdy(spriteUv);\n", uv.c_str());
				s += "\tvar tex0: vec4f;\n\tswitch (i32(in.sprite.x + 0.5)) {\n";
				for (int t = 0; t < SPRITE_TEXTURES; ++t)
					s += format("\t%s { tex0 = textureSampleGrad(sprite%d, spriteSampler%d, spriteUv, spriteDx, spriteDy); }\n",
						t + 1 < SPRITE_TEXTURES ? format("case %d", t).c_str() : "default", t, t);
				s += "\t}\n";
			}
			else if (key.sprites)
				s += format("\tlet tex%d = vec4f(0.0, 0.0, 0.0, 1.0);\n", i);
			else
				s += format("\tlet tex%d = textureSample(texture%d, sampler%d, %s);\n", i, i, i, uv.c_str());
		}
		else
		{
			// Direct3D samples black from a stage without a texture.
			s += format("\tlet tex%d = vec4f(0.0, 0.0, 0.0, 1.0);\n", i);
		}
	}
	for (int i = 0; i < key.stageCount; ++i)
	{
		const Stage& stage = key.stages[i];
		if (stage.colorOp == D3DTOP_DISABLE)
			break;
		const std::string color = operation(i, stage.colorOp, stage.colorArg0, stage.colorArg1, stage.colorArg2, false);
		std::string alpha;
		if (stage.colorOp == D3DTOP_DOTPRODUCT3)
			alpha = operation(i, stage.colorOp, stage.colorArg0, stage.colorArg1, stage.colorArg2, true);
		else if (stage.alphaOp == D3DTOP_DISABLE)
			alpha = i == 0 ? "diffuse.a" : "current.a";
		else
			alpha = operation(i, stage.alphaOp, stage.alphaArg0, stage.alphaArg1, stage.alphaArg2, true);
		s += format("\t%s = vec4f(saturate(%s), saturate(%s));\n", stage.resultTemp ? "temp" : "current", color.c_str(), alpha.c_str());
	}
	if (key.specularEnable)
		s += "\tcurrent = vec4f(saturate(current.rgb + specular.rgb), current.a);\n";
	if (key.alphaFunc != 0 && key.alphaFunc != D3DCMP_ALWAYS)
	{
		// As the hardware compares: alpha and reference in 8 bits.
		s += "\tlet alpha8 = floor(current.a * 255.0 + 0.5);\n";
		static const char* compare[9] = { "", "false", "alpha8 < u.alphaRef.x", "alpha8 == u.alphaRef.x", "alpha8 <= u.alphaRef.x",
			"alpha8 > u.alphaRef.x", "alpha8 != u.alphaRef.x", "alpha8 >= u.alphaRef.x", "true" };
		s += format("\tif (!(%s)) { discard; }\n", compare[key.alphaFunc <= 8 ? key.alphaFunc : 8]);
	}
	if (key.fogMode != FOG_NONE)
		s += "\tcurrent = vec4f(mix(u.fogColor.rgb, current.rgb, in.fog), current.a);\n";
	// A draw of sprites blends one way for all: an additive sprite leaves with no alpha, an alpha-blended one with its
	// alpha multiplied into its color.
	if (key.sprites)
		s += "\tif (in.sprite.y < 0.5) { return vec4f(current.rgb, 0.0); }\n\treturn vec4f(current.rgb * current.a, current.a);\n}\n";
	else
		s += "\treturn current;\n}\n";
	return s;
}

} // namespace

std::string wgslShader(const Key& key)
{
	std::string s = UNIFORMS;
	if (key.instanced == 2)
		s += VOLUME_INSTANCES;
	else if (key.instanced)
		s += INSTANCES;
	if (key.instanced == 3)
		s += BONES;
	s += "struct VertexOut {\n\t@builtin(position) position: vec4f,\n";
	s += "\t@location(0) diffuse: vec4f,\n\t@location(1) specular: vec4f,\n\t@location(2) fog: f32,\n";
	for (int i = 0; i < key.stageCount; ++i)
		s += format("\t@location(%d) tex%d: vec4f,\n", 3 + i, i);
	if (key.sprites)
		s += format("\t@location(%d) @interpolate(flat) sprite: vec2f,\n", 3 + key.stageCount);
	s += "};\n";
	s += vertexShader(key);
	s += fragmentShader(key);
	return s;
}

} // namespace WebFF
