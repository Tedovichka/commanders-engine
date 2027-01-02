// The fixed function pipeline of Direct3D 8 as GLSL ES 3.0 shaders, for the device on WebGL2
// (WebD3D8.cpp): the states that shape the pipeline (the layout of the vertices, the lights, the fog,
// the texture stages, the alpha test) are a key, each key a program, made the first time it is drawn.
// The values (matrices, colors, the lights themselves) are uniforms.
#pragma once

#include <GLES3/gl3.h>

#include <cstdint>
#include <cstring>
#include <string>

namespace WebFF
{

const int MAX_STAGES = 4;
// The textures of a draw of sprites, on the units from 0 (DX8Modern::MAX_SPRITE_TEXTURES).
const int SPRITE_TEXTURES = 16;
const int MAX_LIGHTS = 4;
const int MAX_TEXCOORDS = 8;

// The uniforms of the lighting of the vertex shader, each an array of vec4 that WebDevice::uploadUniforms gives in one
// call: u_material, and u_lighting, the ambient light and then each light in LIGHT_VECTORS.
enum MaterialVector
{
	MATERIAL_DIFFUSE,
	MATERIAL_AMBIENT,
	MATERIAL_SPECULAR,
	MATERIAL_EMISSIVE,
	MATERIAL_POWER,		// in x
	MATERIAL_VECTORS,
};
enum LightVector
{
	LIGHT_DIFFUSE,
	LIGHT_SPECULAR,
	LIGHT_AMBIENT,
	LIGHT_POSITION,
	LIGHT_DIRECTION,
	LIGHT_ATTENUATION,	// range, then the constant, linear and quadratic factors
	LIGHT_SPOT,			// the cosines of half the inner and outer cones, the falloff
	LIGHT_VECTORS,
};
// TheSuperHackers @performance tedovichka 10/11/2026 The lights alone: the ambient light is u_ambient of its own group,
// which each object's light environment changes, and its change built and gave the eight lights again.
const int LIGHTING_VECTORS = MAX_LIGHTS * LIGHT_VECTORS;
inline int lightingVector(int light, LightVector vector) { return light * LIGHT_VECTORS + vector; }

// The attributes of the vertices.
enum Attribute
{
	ATTR_POSITION = 0,
	ATTR_NORMAL = 1,
	ATTR_DIFFUSE = 2,
	ATTR_SPECULAR = 3,
	ATTR_TEXCOORD0 = 4,
	// TheSuperHackers @feature tedovichka 16/11/2026 The modern renderer (dx8modern.h), an instanced draw: what an
	// instance has of its own, after the eight sets of texture coordinates. Three vectors hold its world-view matrix
	// (the rows 1 to 3 of Direct3D's in their xyz, the row 4 in their w), the fourth the index of its light set in x.
	ATTR_INSTANCE0 = 12,
	ATTR_INSTANCE_COUNT = 4,
	// The blend bytes of a vertex of D3DFVF_LASTBETA_UBYTE4, in place of an eighth set of texture coordinates: the
	// index of the bone of a skin's vertex (DX8Modern::SKIN_FVF).
	ATTR_BLEND = 11,
};

// The bones of the frame (12 floats each, the rows of a Matrix3D) as a texture of floats that the vertex shader of a
// draw of skins reads, on a unit of its own: 256 bones a row, three texels each.
const int BONE_UNIT = 9;
const int BONES_PER_ROW = 256;
const int BONE_WIDTH = BONES_PER_ROW * 3;

// The light sets of the frame (DX8Modern::LightSet) as a texture of floats that the vertex shader of an instanced draw
// reads, on a unit after those of the stages: 64 sets a row, each 16 texels of which it fills 13, the ambient light and
// the count, then three texels a light.
const int LIGHT_SET_UNIT = 8;
const int LIGHT_SET_TEXELS = 16;
const int LIGHT_SETS_PER_ROW = 64;
const int LIGHT_SET_WIDTH = LIGHT_SET_TEXELS * LIGHT_SETS_PER_ROW;

enum FogMode : uint8_t
{
	FOG_NONE,
	FOG_LINEAR,
	FOG_EXP,
	FOG_EXP2,
	FOG_SPECULAR_ALPHA, // the fog factor of the vertices themselves
};

enum TexGen : uint8_t
{
	TEXGEN_PASSTHRU,
	TEXGEN_CAMERA_NORMAL,
	TEXGEN_CAMERA_POSITION,
	TEXGEN_CAMERA_REFLECTION,
};

struct Stage
{
	uint8_t colorOp, colorArg0, colorArg1, colorArg2;
	uint8_t alphaOp, alphaArg0, alphaArg1, alphaArg2;
	uint8_t resultTemp;		// the result goes to the temporary register, not to the current one
	uint8_t textured;			// a texture is set for the stage
	uint8_t texcoordIndex;	// the set of texture coordinates of the vertex
	uint8_t texgen;			// TexGen
	uint8_t transformCount;	// D3DTTFF_COUNT1..4, 0 without a texture transform
	uint8_t projected;
	uint8_t pad[2];
};

// Everything that makes one program differ from another. Zeroed before it is filled, so that it compares
// with memcmp.
struct Key
{
	uint8_t rhw;					// transformed vertices (D3DFVF_XYZRHW)
	uint8_t hasNormal, hasDiffuse, hasSpecular;
	uint8_t texcoordCount;
	uint8_t texcoordSize[MAX_TEXCOORDS];
	uint8_t lighting;
	uint8_t lightType[MAX_LIGHTS];	// D3DLIGHTTYPE, 0 for a light that is off
	uint8_t diffuseSource, ambientSource, specularSource, emissiveSource; // D3DMCS_* after COLORVERTEX
	uint8_t specularEnable;
	uint8_t normalize;
	uint8_t fogMode;
	uint8_t rangeFog;
	uint8_t alphaFunc;				// D3DCMPFUNC, 0 without the alpha test
	uint8_t instanced;				// an instanced draw (the DX8Modern::Kind of its instances plus one): 1 the world-view matrix and
									// the lights are each instance's, 2 shadow volumes that the vertex shader extrudes, 3 skins
									// that it deforms by the bones of each instance
	uint8_t sprites;				// a draw of sprites (DX8Modern::Device::Draw_Indexed_Sprites): the texture of stage 0 is the one
									// of each vertex's slot among SPRITE_TEXTURES, and the color leaves with its alpha multiplied in
									// or without alpha, as the vertex's blending says
	uint8_t stageCount;
	Stage stages[MAX_STAGES];

	void clear() { memset(this, 0, sizeof(*this)); }
	bool operator==(const Key& other) const { return memcmp(this, &other, sizeof(*this)) == 0; }
	uint64_t hash() const;
};

// The groups of uniforms; a program uploads a group when the device has changed it since.
enum UniformGroup
{
	GROUP_TRANSFORM,	// world-view, texture matrices
	GROUP_PROJECTION,	// the projection, which the objects of a frame share
	GROUP_VIEWPORT,
	GROUP_MATERIAL,
	GROUP_LIGHTS,		// the lights (in the camera's space)
	GROUP_FOG,
	GROUP_PIXEL,		// texture factor, alpha reference, fog color
	GROUP_AMBIENT,		// the ambient light, which each object's light environment sets
	GROUP_COUNT,
};

struct Program
{
	Key key;
	GLuint program = 0;
	uint32_t generation[GROUP_COUNT];

	GLint worldView, projection, texMatrix[MAX_STAGES];
	GLint view;				///< an instanced draw: the view matrix, which takes the lights of the sets into the camera's space
	GLint viewport, pixelOffset;
	GLint material, lighting, ambient;
	int lightingVectors;	///< the vectors of u_lighting the program reads: up to its last light
#if RTS_ANDROID
	GLint lightingAt[MAX_LIGHTS];		///< u_lighting at the first vector of each light
	uint32_t lightGeneration[MAX_LIGHTS];	///< the generation of each light the program has
#endif
	GLint fogParams;
	GLint textureFactor, alphaRef, fogColor;
};

// The program of a key: made and linked the first time. Null if it fails, which it logs.
Program* getProgram(const Key& key);
// A line in the log for a key whose stage after the first takes its texture and has none: what it draws comes out black,
// as a stage left on by what was drawn before (WebGL and WebGPU, once for each program made).
void noteBlackStage(const Key& key);

// The shaders of a key in WGSL, for WebGPU: the vertex stage vs and the fragment stage fs in one module
// (WebGpuShaders.cpp).
std::string wgslShader(const Key& key);

} // namespace WebFF
