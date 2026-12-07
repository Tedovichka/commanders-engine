/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2026 TheSuperHackers
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
**
**	This program is distributed in the hope that it will be useful,
**	but WITHOUT ANY WARRANTY; without even the implied warranty of
**	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**	GNU General Public License for more details.
**
**	You should have received a copy of the GNU General Public License
**	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

// TheSuperHackers @feature tedovichka 16/11/2026 The modern renderer (docs/modern-render/PLAN.md), an experiment: the
// draws that Direct3D 8 has not, which the engine's own devices add to it (web/device on WebGPU and WebGL2). W3D draws
// each mesh of each object with a draw of its own, after it set that object's world matrix and lights: a battle of
// 4000 units is 20,000 draws a frame, and the frame waits for the thread that makes them, not for the GPU.
//
// - An instanced draw is one draw for every object that shows the same polygons of the same mesh with the same
//   textures, shader and material (a DX8PolygonRendererClass): what differs between the objects goes with it as an
//   array of Instance, the world matrix and the lights of each.
// - The lights of an object (its LightEnvironmentClass: the ambient light and up to four lights) are a LightSet of the
//   frame's table. Objects lit alike, as most are, share one; an instance names its set by its index.
//
// A device that has these draws registers its interface for its IDirect3DDevice8 (Register); d3d8.dll has none, and
// the engine draws as before then.

#pragma once

struct IDirect3DDevice8;
struct IDirect3DBaseTexture8;
class LightEnvironmentClass;
class HTreeClass;
class FrustumClass;
class Matrix3D;

namespace DX8Modern
{
	enum { MAX_LIGHTS = 4 };

	// A light of a set, as Direct3D lights with it (DX8Wrapper::Set_Light_Environment), in the space of the world.
	struct Light
	{
		float diffuse[3];
		float attenuation1;	// of a point light: 1 / (1 + attenuation1 * d + attenuation2 * d * d)
		float vector[3];	// the direction to the light, or the position of a point light
		float range;		// of a point light, beyond which it does not light; 0 for a directional light
		float ambient[3];	// of a point light
		float attenuation2;
	};

	// The lights of one object: 208 bytes, the unused lights and fields zero, so that equal sets have equal bytes.
	struct LightSet
	{
		float ambient[3];	// the ambient light of Direct3D (D3DRS_AMBIENT), as its 8 bits a channel
		float count;		// the lights of the set
		Light lights[MAX_LIGHTS];	// the first one alone lights specular, as Set_Light_Environment has it
	};

	// What differs between the objects of an instanced draw: 64 bytes.
	struct Instance
	{
		float world[12];	// the rows of the Matrix3D of the mesh; not read for a skin, which its bones place
		unsigned lightSet;	// the index of its LightSet in the frame's table
		unsigned firstBone;	// a skin: the index of the first bone of its hierarchy in the frame's table of bones
		float uv[2];		// a rigid mesh: added to the texture coordinates of the first stage, after its texture matrix
							// (the scroll of a tank's tread, which each tank has its own)
	};

	// What the instances of a draw are.
	enum Kind
	{
		KIND_RIGID,			// Instance: meshes placed by their world matrix, lit by their light sets
		KIND_SHADOW_VOLUME,	// VolumeInstance: stencil shadow volumes, extruded by the vertex shader
		KIND_SKINNED,		// Instance: skins, each vertex placed by the bone of the instance's hierarchy that it names
	};

	// The vertices of a skin for KIND_SKINNED, in a static buffer (D3DFVF_XYZB1|D3DFVF_LASTBETA_UBYTE4|D3DFVF_NORMAL|
	// D3DFVF_DIFFUSE|D3DFVF_TEX2, 48 bytes): the position and the normal at rest, the color and two sets of texture
	// coordinates as the vertices that W3D deforms on the CPU have them (VertexFormatXYZNDUV2), and as the one blend
	// value four bytes with the index of the vertex's bone, the low byte first. W3D binds a vertex to one bone, so
	// there are no weights. Written by this struct: FVFInfoClass does not place the blend values of every format.
	const unsigned SKIN_FVF = 0x006 /*D3DFVF_XYZB1*/ | 0x1000 /*D3DFVF_LASTBETA_UBYTE4*/ | 0x010 /*D3DFVF_NORMAL*/
		| 0x040 /*D3DFVF_DIFFUSE*/ | 0x200 /*D3DFVF_TEX2*/;
	struct SkinVertex
	{
		float position[3];
		unsigned bone;
		float normal[3];
		unsigned diffuse;
		float uv0[2];
		float uv1[2];
	};

	// An instance of KIND_SHADOW_VOLUME, 64 bytes as an Instance: the shadow volume of one mesh of a caster. The vertex
	// shader extrudes the silhouette of the mesh away from the light, as W3DVolumetricShadow builds it on the CPU.
	struct VolumeInstance
	{
		float world[12];	// the rows of the Matrix3D of the mesh
		float light[3];		// the position of the light in the world
		float extrude;		// a vertex v of the silhouette goes to v + (v - light) * extrude
	};

	// The vertices of the mesh that KIND_SHADOW_VOLUME draws (D3DFVF_XYZ|D3DFVF_NORMAL|D3DFVF_TEX1): four vertices and
	// two triangles for each edge of the shadow geometry, a quad that has no area unless the edge is on the silhouette.
	// The position is that of an end of the edge. The normal is that of a polygon at the edge, and the first texture
	// coordinate its plane (the normal times a point of it). The second coordinate says when the vertex is extruded:
	// 0 never, 1 when the light does not see that polygon, 2 when it does (the far side of an edge with one polygon).
	const unsigned VOLUME_FVF = 0x002 /*D3DFVF_XYZ*/ | 0x010 /*D3DFVF_NORMAL*/ | 0x100 /*D3DFVF_TEX1*/;
	struct VolumeVertex
	{
		float position[3];
		float normal[3];
		float plane;
		float mode;
	};

	// Sprites (step (d) of the plan): the triangles of the sorting pool that an instanced draw cannot show, since each
	// has its place in the order of depth, but that differ in nothing but their texture and their blending. A draw
	// of sprites has up to so many textures at once; each vertex names its own in its second set of texture
	// coordinates: the slot of the texture (the first coordinate) and the blending (the second: SPRITE_ADDITIVE, the
	// color is added to what is there; SPRITE_ALPHA, it is blended in by its alpha).
	enum { MAX_SPRITE_TEXTURES = 16 };
	enum { SPRITE_ADDITIVE = 0, SPRITE_ALPHA = 1 };

	// The draws of a device beyond Direct3D 8. Each takes the states of the device as a draw of Direct3D does (the
	// textures, the material, the render and stage states, the stream, the indices, the view and the projection), but
	// for the world matrix and the lights, which are the instances'.
	class Device
	{
	public:
		// The sets of the frame's table from the index first on, which later instanced draws name. A frame gives
		// them in order from 0; the sets of the frame before are forgotten.
		virtual void Set_Light_Sets(unsigned first, unsigned count, const LightSet* sets) = 0;
		// The bones of the frame's table from the index first on, each the 12 floats of the Matrix3D that takes its
		// vertices into the world, which later draws of skins name. In order from 0 each frame, as the light sets.
		virtual void Set_Bones(unsigned first, unsigned count, const float* bones) = 0;
		// DrawIndexedPrimitive for each instance. kind is a Kind; the instances are of its struct, 64 bytes each.
		virtual void Draw_Indexed_Instanced(unsigned primitive_type, unsigned min_index, unsigned vertex_count,
			unsigned start_index, unsigned primitive_count, const void* instances, unsigned instance_count, unsigned kind) = 0;
		// DrawIndexedPrimitive of a list of triangles that are sprites (above): the texture of stage 0 is that of each
		// vertex's slot among textures, sampled as stage 0 samples, and the device blends by each vertex's blending,
		// whatever blending its states have. texture_count is MAX_SPRITE_TEXTURES at most.
		virtual void Draw_Indexed_Sprites(unsigned min_index, unsigned vertex_count, unsigned start_index,
			unsigned primitive_count, IDirect3DBaseTexture8* const* textures, unsigned texture_count) = 0;

	protected:
		~Device() {}
	};

	// A device says that it has the draws, and that it goes (the interface null).
	void Register(IDirect3DDevice8* d3d, Device* device);
	// The interface of a device of Direct3D, or null.
	Device* Find(IDirect3DDevice8* d3d);
	// The interface of the device that DX8Wrapper draws on, or null.
	Device* Current();

	// The parts of the renderer, each with a switch of its own, for comparisons.
	enum Feature
	{
		FEATURE_RIGID = 2,		// rigid meshes instanced (dx8renderer.cpp)
		FEATURE_VOLUMES = 4,	// shadow volumes extruded by the vertex shader (W3DVolumetricShadow.cpp)
		FEATURE_SKINS = 8,		// skins deformed by the vertex shader, instanced (dx8renderer.cpp)
		FEATURE_PREPARE = 16,	// what the draws of an object need, prepared for all visible objects at once on the
								// threads of the game's pool (RTS3DScene::prepareObjects; the pass below)
		FEATURE_SPRITES = 32,	// the sprites of the sorting pool in draws of several textures (sortingrenderer.cpp)
		FEATURE_SCROLL = 64,	// rigid meshes with a scroll of their own for their texture instanced too, the scroll in
								// the instance (Instance::uv): the treads of the tanks (dx8renderer.cpp)
		FEATURE_TERRAIN = 128,	// the tiles of the terrain out of the camera's view are not drawn (HeightMap.cpp); for
								// every device, as the pass is
		FEATURE_ALL = ~1u,
	};
	// Whether the engine draws with a part: the device of DX8Wrapper has the draws, and nothing switched the part off.
	// The switch is the page's ?modern= or COMMANDERS_MODERN in the environment: 0 draws all as Direct3D 8 does, 1 (or
	// nothing) has every part on, another number is the sum of the parts that are on. Asked again for each draw: cheap.
	bool Enabled(unsigned feature = FEATURE_RIGID);
	// The switch, as the number above.
	void Set_Wanted(unsigned parts);
	// Whether the switch has a part on, whatever the device draws with: the pass over the objects prepares what the
	// draws of Direct3D 8 need too (the lights of an object, which of its meshes are in view).
	bool Wanted(unsigned feature);

	// The pass over the visible objects (step (g) of the plan). W3D asked each object in turn, on the engine's
	// thread, what its draws need: its light environment, which of its meshes are in view, their matrices. A scene now
	// lists its visible objects, gives each its places in the tables of the frame, and has the threads of the game's
	// pool fill them (WW3D::Parallel_For): an object writes only what is its own. What the threads share they only read,
	// but for the two tables that give out places (Light_Set_Of_Apart, Take_Bones). Then the objects render in their
	// order on the engine's thread as before, and find the work done.
	//
	// What the pass found a mesh to be, for its Render (MeshClass::Prepare_Apart):
	enum Prepared
	{
		PREPARED_NONE,		// nothing: Render finds out, as before
		PREPARED_CULLED,	// out of view
		PREPARED_VISIBLE,	// in view, and it has its object's light environment
		PREPARED_DIRECT,	// ... and its instance is in its slot of the frame's instances: its polygon renderers draw it
							// from there, with no render task (DX8TextureCategoryClass::Add_Instance)
	};
	// What the threads of a pass read.
	struct Pass
	{
		unsigned stamp;					// of the pass, never 0: what it prepared is marked with it
		const FrustumClass* frustum;	// of the camera
		const Matrix3D* camera;			// its transform
		bool rigid;						// the rigid meshes may be drawn from their slots
		bool skins;						// the skins too
		bool scroll;					// the rigid meshes with a scroll of their own for their texture too
		bool sorting;					// WW3D::Is_Sorting_Enabled()
	};
	// The stamp of the pass whose objects render now; 0 when none does, and what a pass prepared is not to be used.
	extern unsigned ThePassStamp;
	// ThePassStamp while an object of the pass renders with the light environment that the pass made for it, and no
	// procedural material pass, override or alpha: then a mesh found PREPARED_DIRECT may be drawn from its slot. Else 0.
	extern unsigned TheDirectStamp;
	// A new pass, and its stamp; the end of the pass whose objects rendered. On the engine's thread.
	unsigned Begin_Pass();
	void End_Pass();

	// The frame's instances: places for count more, and the index of the first. On the engine's thread, before the
	// threads fill them. The places hold until every instance drawn from them has been drawn.
	unsigned Reserve_Instances(unsigned count);
	Instance& Frame_Instance(unsigned slot);
	// A mesh was queued to be drawn from its slot, and count of them were drawn (dx8renderer.cpp).
	void Slots_Queued(unsigned count);
	void Slots_Drawn(unsigned count);

	// As Light_Set_Of, from a thread of a pass: after Reserve_Light_Sets, on the engine's thread, made room in the
	// frame's table for as many sets as the threads may add (one for each object at most).
	void Reserve_Light_Sets(unsigned count);
	unsigned Light_Set_Of_Apart(const LightEnvironmentClass& env);
	// Room in the frame's table of bones for the threads of a pass to take count bones in all. On the engine's thread.
	void Reserve_Bones(unsigned count);
	// From a thread of a pass: the place of count bones of the table, 12 floats each, which the caller fills, and the
	// index of the first.
	float* Take_Bones(unsigned count, unsigned& first);

	// The index of the set of these lights in the frame's table: the same lights give the same index. The environment
	// remembers its index for the frame, and its copies with it (the meshes of one object).
	unsigned Light_Set_Of(const LightEnvironmentClass& env);
	// Gives the device the sets added since the last call. Before an instanced draw that names them.
	void Flush_Light_Sets();

	// The index of the first bone of a hierarchy in the frame's table of bones. Its pivots, as they are now, go into
	// the table the first time a frame asks: the meshes of one object share them.
	unsigned Bones_Of(const HTreeClass& tree);
	// Gives the device the bones added since the last call. Before a draw of skins that names them.
	void Flush_Bones();

	// Which part of the frame the engine draws now, for the count of the draws of each part in the frame log: what is
	// left to take, measured rather than guessed. A draw counts for the innermost scope around it.
	enum Phase
	{
		PHASE_OTHER,			// the interface, and whatever has no scope
		PHASE_TERRAIN,
		PHASE_RIGID,			// the rigid meshes of the mesh renderer, instanced or not, with their material passes
		PHASE_SKIN,				// its skins
		PHASE_MESH_DECAL,		// its decal meshes and delayed material passes
		PHASE_SHADOW_DECAL,		// the shadows that are decals
		PHASE_TREES,
		PHASE_SHADOW_VOLUME,	// the stencil shadows
		PHASE_STATIC_SORT,		// the static sort lists (water)
		PHASE_TRANSLUCENT,		// the translucent meshes
		PHASE_SORTED,			// the particles and the sorting renderer
		PHASE_COUNT
	};
	extern unsigned TheCurrentPhase;
	extern unsigned ThePhaseDraws[PHASE_COUNT];
	// The draws made while the occluded objects go into the stencil, whatever their phase.
	extern bool TheOccludedPass;
	extern unsigned TheOccludedDraws;
	struct PhaseScope
	{
		const unsigned previous;
		explicit PhaseScope(Phase phase) : previous(TheCurrentPhase) { TheCurrentPhase = phase; }
		~PhaseScope() { TheCurrentPhase = previous; }
	};
	// A draw reached the device, on the game's thread.
	inline void Count_Draw()
	{
		++ThePhaseDraws[TheCurrentPhase];
		if (TheOccludedPass)
			++TheOccludedDraws;
	}

	// What the renderer did since the log last asked (web/device/WebMain.cpp).
	struct Stats
	{
		unsigned draws;			// instanced draws
		unsigned instances;		// the instances of them: the draws that Direct3D 8 would have made
		unsigned classic;		// draws of rigid meshes that stayed as they were, and why:
		unsigned classicLights;	//   the mesh has no light environment
		unsigned classicOverride;	//   its alpha is overridden, or its scroll while FEATURE_SCROLL is off
		unsigned classicPass;	//   a procedural material pass draws on it this frame
		unsigned classicSorted;	//   its polygons are sorted
		unsigned lightSets;		// sets of the frames, in all
		unsigned frames;		// frames that had light sets
		unsigned volumeDraws;	// instanced draws of shadow volumes, both passes of the stencil
		unsigned volumes;		// the shadow volumes of the frames that the vertex shader extruded
		unsigned volumesClassic;	// ... and those the CPU built, as before
		unsigned skinDraws;		// instanced draws of skins
		unsigned skins;			// the skins of them, which the vertex shader deformed
		unsigned skinsClassic;	// skins that the CPU deformed, as before
		unsigned bones;			// bones given to the device
		unsigned passes;		// passes over the visible objects on the threads
		unsigned passObjects;	// the objects of them
		unsigned passMicros;	// what the threads' part of them took of the engine's thread, microseconds
		unsigned passMicrosMost;	// ... the longest of them
		unsigned direct;		// meshes drawn from their slots of the frame's instances, with no render task
		unsigned scrolled;		// instances of materials that scroll their texture, each with its offset (the treads)
		// The sorting pool (sortingrenderer.cpp): what it holds and draws.
		unsigned poolNodes;		// nodes of its flushes
		unsigned poolPolygons;	// their triangles
		unsigned poolRuns;		// the runs of one render state that it drew them in
		unsigned poolSpritePolygons;	// triangles drawn as sprites
		unsigned poolSpriteDraws;	// the draws of sprites among the runs
		unsigned poolSpriteTextures;	// the textures of the sprites of a flush
		unsigned poolLitVertices;	// vertices of lit meshes that the pool lit itself, to draw them as sprites
		unsigned poolNoSlot;		// triangles that could be sprites, but their texture had no slot
		unsigned poolOther;		// nodes that are no sprites
	};
	extern Stats TheStats;
}
