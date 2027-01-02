/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2025 Electronic Arts Inc.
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

/***********************************************************************************************
 ***              C O N F I D E N T I A L  ---  W E S T W O O D  S T U D I O S               ***
 ***********************************************************************************************
 *                                                                                             *
 *                 Project Name : ww3d                                                         *
 *                                                                                             *
 *                     $Archive:: /Commando/Code/ww3d2/sortingrenderer.cpp                    $*
 *                                                                                             *
 *              Original Author:: Greg Hjelstrom                                               *
 *                                                                                             *
 *                       Author : Kenny Mitchell                                               *
 *                                                                                             *
 *                     $Modtime:: 06/27/02 1:27p                                              $*
 *                                                                                             *
 *                    $Revision:: 2                                                           $*
 *                                                                                             *
 * 06/26/02 KM Matrix name change to avoid MAX conflicts                                       *
 * 06/27/02 KM Changes to max texture stage caps																*
 *---------------------------------------------------------------------------------------------*
 * Functions:                                                                                  *
 * - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - */

#include "sortingrenderer.h"
#include "ww3d.h"
#include <vector>
#include "dx8vertexbuffer.h"
#include "dx8indexbuffer.h"
#include "dx8wrapper.h"
#include "vertmaterial.h"
#include "texture.h"
#include "d3d8.h"
#include "d3dx8math.h"
#include "statistics.h"
#include "dx8modern.h"
#include "shader.h"
#include <WWDebug/wwprofile.h>
#include <algorithm>
#include <cfloat>
#include <list>
#include <optional>


bool SortingRendererClass::_EnableTriangleDraw=true;
static unsigned DEFAULT_SORTING_POLY_COUNT = 16384;	// (count * 3) must be less than 65536
static unsigned DEFAULT_SORTING_VERTEX_COUNT = 32768;	// count must be less than 65536

void SortingRendererClass::SetMinVertexBufferSize( unsigned val )
{
	DEFAULT_SORTING_VERTEX_COUNT = val;
	DEFAULT_SORTING_POLY_COUNT = val/2;	//typically have 2:1 vertex:triangle ratio.
}

struct ShortVectorIStruct
{
	unsigned short i;
	unsigned short j;
	unsigned short k;
};

struct TempIndexStruct
{
	ShortVectorIStruct tri;
	unsigned short idx;
	float z;
};

bool operator <(const TempIndexStruct &l, const TempIndexStruct &r) { return l.z < r.z; }
bool operator <=(const TempIndexStruct &l, const TempIndexStruct &r) { return l.z <= r.z; }
bool operator >(const TempIndexStruct &l, const TempIndexStruct &r) { return l.z > r.z; }
bool operator >=(const TempIndexStruct &l, const TempIndexStruct &r) { return l.z >= r.z; }
bool operator ==(const TempIndexStruct &l, const TempIndexStruct &r) { return l.z == r.z; }
// ----------------------------------------------------------------------------
static
void InsertionSort(TempIndexStruct *begin, TempIndexStruct *end)
{
	for (TempIndexStruct *iter = begin + 1; iter < end; ++iter) {
		TempIndexStruct val = iter[0];
		TempIndexStruct *insert = iter;
		while (insert != begin && insert[-1] > val) {
			insert[0] = insert[-1];
			insert -= 1;
		}
		insert[0] = val;
	}
}

// ----------------------------------------------------------------------------
static
void Sort(TempIndexStruct *begin, TempIndexStruct *end)
{
	const int diff = end - begin;
	if (diff <= 16) {
		// Insertion sort has less overhead for small arrays
		InsertionSort(begin, end);
	} else {
		// Choose the median of begin, mid, and (end - 1) as the partitioning element.
		// Rearrange so that *(begin + 1) <= *begin <= *(end - 1).  These will be guard
		// elements.
		TempIndexStruct *mid = begin + diff/2;
		std::swap(mid[0], begin[1]);
		if (begin[1] > end[-1]) {
			std::swap(begin[1], end[-1]);
		}
		if (begin[0] > end[-1]) {
			std::swap(begin[0], end[-1]);
		}
		if (begin[1] > begin[0]) {
			std::swap(begin[1], begin[0]);
		}

		// *begin is now the partitioning element
		TempIndexStruct *begin1 = begin + 1;	// TODO: Temp fix until I find out who is passing me NaN
		TempIndexStruct *end1 = end - 1;			// TODO: Temp fix until I find out who is passing me NaN
		TempIndexStruct *left = begin + 1;
		TempIndexStruct *right = end - 1;
		for (;;) {
#if 0		// TODO: Temp fix until I find out who is passing me NaN.
			do ++left; while (left[0] < begin[0]);		// Scan up to find element >= than partition
			do --right; while (right[0] > begin[0]);	// Scan down to find element <= than partition
#else
			do ++left; while (left < end1 && left[0] < begin[0]);		// Scan up to find element >= than partition
			do --right; while (right > begin1 && right[0] > begin[0]);	// Scan down to find element <= than partition
#endif
			if (right < left) break;									// Pointers crossed.  Partitioning completed.
			std::swap(left[0], right[0]);							// Exchange elements.
		}
		std::swap(begin[0], right[0]);							// Insert partition element

		// Sort the smaller subarray first then the larger
		if (right - begin > end - (right + 1)) {
			Sort(right + 1, end);
			Sort(begin, right);
		} else {
			Sort(begin, right);
			Sort(right + 1, end);
		}
	}
}

// TheSuperHackers @performance tedovichka 16/11/2026 The triangles of the pool by their depth, the least first, as
// Sort orders them: a battle has 13,000 of them a frame, and the comparisons took 1.9% of the engine's thread. Three
// passes that count the triangles by eleven bits of the depth each, from the lowest; triangles of one depth stay in
// the order they came. The bits of a float order as the float does once the sign is turned: all bits of a negative
// one, the sign bit of the others.
static void Sort_By_Depth(TempIndexStruct *begin, unsigned count)
{
	if (count < 512) {
		Sort(begin, begin + count);
		return;
	}
	static std::vector<TempIndexStruct> scratch;
	if (scratch.size() < count) scratch.resize(count);
	static unsigned counts[3][2048];
	memset(counts, 0, sizeof(counts));
	auto key_of = [](float z) -> unsigned {
		unsigned bits;
		memcpy(&bits, &z, sizeof(bits));
		return bits ^ ((unsigned)((int)bits >> 31) | 0x80000000u);
	};
	for (unsigned i=0;i<count;++i) {
		const unsigned key = key_of(begin[i].z);
		counts[0][key & 0x7FF]++;
		counts[1][(key >> 11) & 0x7FF]++;
		counts[2][key >> 22]++;
	}
	for (int pass=0;pass<3;++pass) {
		unsigned sum = 0;
		const unsigned buckets = pass == 2 ? 1024 : 2048;
		for (unsigned b=0;b<buckets;++b) {
			const unsigned n = counts[pass][b];
			counts[pass][b] = sum;
			sum += n;
		}
	}
	TempIndexStruct *from = begin;
	TempIndexStruct *to = scratch.data();
	for (int pass=0;pass<3;++pass) {
		const int shift = pass * 11;
		const unsigned mask = pass == 2 ? 0x3FF : 0x7FF;
		for (unsigned i=0;i<count;++i) {
			const unsigned key = key_of(from[i].z);
			to[counts[pass][(key >> shift) & mask]++] = from[i];
		}
		std::swap(from, to);
	}
	// Three passes: the last one wrote the scratch.
	memcpy(begin, scratch.data(), sizeof(TempIndexStruct) * count);
}

// ----------------------------------------------------------------------------

class SortingNodeStruct
{
	W3DMPO_CODE(SortingNodeStruct)

public:
	RenderStateStruct sorting_state;

	Vector3 transformed_center;
	unsigned short start_index;			// First index used in the ib
	unsigned short polygon_count;			// Polygon count to process (3 indices = one polygon)
	unsigned short min_vertex_index;		// First index used in the vb
	unsigned short vertex_count;			// Number of vertices used in vb
};

// TheSuperHackers @performance tedovichka 16/11/2026 Vectors: a list allocated an element for each of the thousand
// nodes of a frame, twice (0.5% of the engine's thread).
typedef std::vector<SortingNodeStruct*> SortingNodeStructList;
static SortingNodeStructList sorted_list;
static SortingNodeStructList unsorted_list;
static SortingNodeStructList clean_list;
static unsigned total_sorting_vertices;

static SortingNodeStruct* Get_Sorting_Struct()
{
	if (!clean_list.empty()) {
		SortingNodeStruct* state = clean_list.back();
		clean_list.pop_back();
		return state;
	}
	return W3DNEW SortingNodeStruct();
}

// ----------------------------------------------------------------------------
//
// Temporary arrays for the sorting system
//
// ----------------------------------------------------------------------------

static TempIndexStruct* temp_index_array;
static unsigned temp_index_array_count;

static TempIndexStruct* Get_Temp_Index_Array(unsigned count)
{
	if (count < DEFAULT_SORTING_POLY_COUNT)
		count = DEFAULT_SORTING_POLY_COUNT;
	if (count>temp_index_array_count) {
		delete[] temp_index_array;
		temp_index_array=W3DNEWARRAY TempIndexStruct[count];
		temp_index_array_count=count;
	}
	return temp_index_array;
}

// ----------------------------------------------------------------------------
//
// Insert triangles to the sorting system.
//
// ----------------------------------------------------------------------------

void SortingRendererClass::Insert_Triangles(
	const SphereClass& bounding_sphere,
	unsigned short start_index,
	unsigned short polygon_count,
	unsigned short min_vertex_index,
	unsigned short vertex_count)
{
	if (!WW3D::Is_Sorting_Enabled()) {
		DX8Wrapper::Draw_Triangles(start_index,polygon_count,min_vertex_index,vertex_count);
		return;
	}

	SNAPSHOT_SAY(("SortingRenderer::Insert(start_i: %d, polygons : %d, min_vi: %d, vertex_count: %d)",
		start_index,polygon_count,min_vertex_index,vertex_count));


	DX8_RECORD_SORTING_RENDER(polygon_count,vertex_count);

	SortingNodeStruct* state=Get_Sorting_Struct();

	DX8Wrapper::Get_Render_State(state->sorting_state);

 	WWASSERT(
		((state->sorting_state.index_buffer_type==BUFFER_TYPE_SORTING || state->sorting_state.index_buffer_type==BUFFER_TYPE_DYNAMIC_SORTING) &&
		(state->sorting_state.vertex_buffer_types[0]==BUFFER_TYPE_SORTING || state->sorting_state.vertex_buffer_types[0]==BUFFER_TYPE_DYNAMIC_SORTING)));


	state->start_index=start_index;
	state->polygon_count=polygon_count;
	state->min_vertex_index=min_vertex_index;
	state->vertex_count=vertex_count;

	if (bounding_sphere.Is_Valid())
	{
		D3DXMATRIX mtx=(D3DXMATRIX&)state->sorting_state.world*(D3DXMATRIX&)state->sorting_state.view;
		D3DXVECTOR3 vec=(D3DXVECTOR3&)bounding_sphere.Center;
		D3DXVECTOR4 transformed_vec;
		D3DXVec3Transform(
			&transformed_vec,
			&vec,
			&mtx);
		state->transformed_center=Vector3(transformed_vec[0],transformed_vec[1],transformed_vec[2]);

		Insert_To_Sorted_List(state);
	}
	else
	{
		// TheSuperHackers @perf stephanmeesters 04/07/2026 Nodes without bounding information do not require sorting.
		state->transformed_center = Vector3(0.0f, 0.0f, 0.0f);
		unsorted_list.push_back(state);
	}

#ifdef DEBUG_CRASHING
	SortingVertexBufferClass* vertex_buffer=static_cast<SortingVertexBufferClass*>(state->sorting_state.vertex_buffers[0]);
	WWASSERT(vertex_buffer);
	WWASSERT(state->vertex_count<=vertex_buffer->Get_Vertex_Count());

	unsigned short* indices=nullptr;
	SortingIndexBufferClass* index_buffer=static_cast<SortingIndexBufferClass*>(state->sorting_state.index_buffer);
	WWASSERT(index_buffer);
	indices=index_buffer->index_buffer;
	WWASSERT(indices);
	indices+=state->start_index;
	indices+=state->sorting_state.iba_offset;

	for (int i=0;i<state->polygon_count;++i) {
		unsigned short idx1=indices[i*3]-state->min_vertex_index;
		unsigned short idx2=indices[i*3+1]-state->min_vertex_index;
		unsigned short idx3=indices[i*3+2]-state->min_vertex_index;
		WWASSERT(idx1<state->vertex_count);
		WWASSERT(idx2<state->vertex_count);
		WWASSERT(idx3<state->vertex_count);
	}
#endif // DEBUG_CRASHING
}

// ----------------------------------------------------------------------------
//
// Insert triangles to the sorting system, with no bounding information.
//
// ----------------------------------------------------------------------------

void SortingRendererClass::Insert_Triangles(
	unsigned short start_index,
	unsigned short polygon_count,
	unsigned short min_vertex_index,
	unsigned short vertex_count)
{
	Insert_Triangles(SphereClass(),start_index,polygon_count,min_vertex_index,vertex_count);
}

// ----------------------------------------------------------------------------
//
// Flush all sorting polygons.
//
// ----------------------------------------------------------------------------

void Release_Refs(SortingNodeStruct* state)
{
	int i;
	for (i=0;i<MAX_VERTEX_STREAMS;++i) {
		REF_PTR_RELEASE(state->sorting_state.vertex_buffers[i]);
	}
	REF_PTR_RELEASE(state->sorting_state.index_buffer);
	REF_PTR_RELEASE(state->sorting_state.material);
	for (i=0;i<DX8Wrapper::Get_Current_Caps()->Get_Max_Textures_Per_Pass();++i)
	{
		REF_PTR_RELEASE(state->sorting_state.Textures[i]);
	}
}

static unsigned overlapping_node_count;
static unsigned overlapping_polygon_count;
static unsigned overlapping_vertex_count;
static const unsigned MAX_OVERLAPPING_NODES=4096;
static SortingNodeStruct* overlapping_nodes[MAX_OVERLAPPING_NODES];

// ----------------------------------------------------------------------------

// TheSuperHackers @performance tedovichka 05/11/2026 The nodes are sorted once, in Flush (Sort_By_Center), not by a
// walk of the list for each node: the walks over some 600 sorted meshes of a battle took 0.6% of its frame.
void SortingRendererClass::Insert_To_Sorted_List(SortingNodeStruct *state)
{
	sorted_list.push_back(state);
}

// The order the walk of the list for each node gave: the greater Z of the center first, and nodes of the same Z in the
// order they came (std::list::sort is stable). A center that is not a number goes last.
static float Center_Sort_Key(const SortingNodeStruct* node)
{
	const float z = node->transformed_center.Z;
	return z == z ? z : -FLT_MAX;
}

static bool Sort_By_Center(const SortingNodeStruct* a, const SortingNodeStruct* b)
{
	return Center_Sort_Key(a) > Center_Sort_Key(b);
}

// ----------------------------------------------------------------------------

void SortingRendererClass::Insert_To_Sorting_Pool(SortingNodeStruct* state)
{
	if (overlapping_node_count>=MAX_OVERLAPPING_NODES) {
		Release_Refs(state);
		delete state;
		WWASSERT(0);
		return;
	}

	overlapping_nodes[overlapping_node_count]=state;
	overlapping_vertex_count+=state->vertex_count;
	overlapping_polygon_count+=state->polygon_count;
	overlapping_node_count++;
}

// ----------------------------------------------------------------------------
//static unsigned prevLight = 0xffffffff;

static void Apply_Render_State(RenderStateStruct& render_state)
{
	DX8Wrapper::Set_Shader(render_state.shader);

	DX8Wrapper::Set_Material(render_state.material);

	for (int i=0;i<DX8Wrapper::Get_Current_Caps()->Get_Max_Textures_Per_Pass();++i)
	{
		DX8Wrapper::Set_Texture(i,render_state.Textures[i]);
	}

	DX8Wrapper::_Set_DX8_Transform(D3DTS_WORLD,render_state.world);
	DX8Wrapper::_Set_DX8_Transform(D3DTS_VIEW,render_state.view);


	if (!render_state.material->Get_Lighting())
		return;	//no point changing lights if they are ignored.
  //prevLight = render_state.lightsHash;

	if (render_state.LightEnable[0]) {
		DX8Wrapper::Set_DX8_Light(0,&render_state.Lights[0]);
		if (render_state.LightEnable[1]) {
			DX8Wrapper::Set_DX8_Light(1,&render_state.Lights[1]);
			if (render_state.LightEnable[2]) {
				DX8Wrapper::Set_DX8_Light(2,&render_state.Lights[2]);
				if (render_state.LightEnable[3]) {
					DX8Wrapper::Set_DX8_Light(3,&render_state.Lights[3]);
				}
				else {
					DX8Wrapper::Set_DX8_Light(3,nullptr);
				}
			}
			else {
				DX8Wrapper::Set_DX8_Light(2,nullptr);
			}
		}
		else {
			DX8Wrapper::Set_DX8_Light(1,nullptr);
		}
	}
	else {
		DX8Wrapper::Set_DX8_Light(0,nullptr);
	}


}

// TheSuperHackers @performance tedovichka 05/11/2026 Whether two nodes leave the device as Apply_Render_State leaves it:
// the runs of nodes that follow each other with the same state are drawn in one draw. The particles of the systems of
// one kind (a smoke, a fire) are nodes of the same state, whose triangles the sort by depth mixes, and a battle drew
// some 5,300 runs of the pool a frame, of 18,300 draws.
static bool Same_Render_State(const RenderStateStruct& a, const RenderStateStruct& b)
{
	if (a.shader.Get_Bits() != b.shader.Get_Bits() || a.material != b.material)
		return false;
	for (int i=0;i<DX8Wrapper::Get_Current_Caps()->Get_Max_Textures_Per_Pass();++i)
	{
		if (a.Textures[i] != b.Textures[i])
			return false;
	}
	if (memcmp(&a.world, &b.world, sizeof(D3DMATRIX)) != 0 || memcmp(&a.view, &b.view, sizeof(D3DMATRIX)) != 0)
		return false;
	if (!a.material->Get_Lighting())
		return true;	// the lights are not applied
	for (int i=0;i<4;++i)
	{
		if (a.LightEnable[i] != b.LightEnable[i])
			return false;
		if (!a.LightEnable[i])
			return true;	// the lights are applied up to the first that is off
		if (memcmp(&a.Lights[i], &b.Lights[i], sizeof(D3DLIGHT8)) != 0)
			return false;
	}
	return true;
}

// ----------------------------------------------------------------------------

// TheSuperHackers @feature tedovichka 16/11/2026 The modern renderer, step (d) (dx8modern.h, docs/modern-render/
// PLAN.md): the sprites of the pool. The pool sorts the triangles of all its nodes by depth and draws them in runs of
// one render state. The triangles of the particles of a battle mix with each other and with the small lit meshes of
// the effects (muzzle flashes, rotors, lights), so a run was two triangles long and a frame had some 7,000 of them.
// A node is a sprite when its draw needs nothing beyond its vertices but one texture and additive or alpha blending.
// The pool makes the lit meshes that are close to that into sprites itself: it lights their vertices as Direct3D
// would and takes them into the space of the camera (Pool_Vertices, on the pool's threads). Sprites that follow each
// other in the order of depth are one draw then, whatever their textures and their blending: each vertex names the
// slot of its texture and its blending (DX8Modern::Device::Draw_Indexed_Sprites).
enum
{
	POOL_OTHER = 0,	// no sprite: drawn as before
	POOL_SPRITE,		// unlit, as the particles are
	POOL_LIT,			// lit by its material and its lights: the pool lights its vertices
};
enum { POOL_NO_SLOT = 255 };
struct PoolNodeStruct
{
	unsigned char		kind;				// POOL_*
	unsigned char		mode;				// DX8Modern::SPRITE_ADDITIVE or SPRITE_ALPHA
	unsigned char		slot;				// of its texture among those of the flush's draws of sprites, or POOL_NO_SLOT
	unsigned char		cull;				// its triangles that face away are not drawn
	unsigned char		transform;		// its vertices are not in the space of the camera yet
	unsigned				class_bits;		// its shader but for the blending and the culling: sprites of one draw have the same
	unsigned				sampler;			// how its texture is sampled: the same too
};
struct PoolTextureStruct
{
	TextureBaseClass *	texture;
	unsigned					polygons;
};
static std::vector<PoolNodeStruct>		pool_nodes;
static std::vector<PoolTextureStruct>	pool_textures;
static VertexMaterialClass *				pool_material;		// of the draws of sprites: unlit, the color of the vertices

// What a node of the pool is, and what its draw as a sprite needs to know.
static void Pool_Node(const RenderStateStruct& state, PoolNodeStruct& node)
{
	memset(&node, 0, sizeof(node));
	node.slot = POOL_NO_SLOT;

	VertexMaterialClass* material = state.material;
	TextureBaseClass* texture = state.Textures[0];
	if (material == nullptr || texture == nullptr || state.Textures[1] != nullptr) return;
	if (texture->Get_Asset_Type() != TextureBaseClass::TEX_REGULAR) return;
	if (material->Peek_Mapper(0) != nullptr || material->Get_UV_Source(0) != 0) return;

	// The texture times the color of the vertex, read against the depth and not written to it.
	const ShaderClass& shader = state.shader;
	if (shader.Get_Alpha_Test() != ShaderClass::ALPHATEST_DISABLE || shader.Get_Depth_Mask() != ShaderClass::DEPTH_WRITE_DISABLE) return;
	if (shader.Get_Texturing() != ShaderClass::TEXTURING_ENABLE || shader.Get_Primary_Gradient() != ShaderClass::GRADIENT_MODULATE
		|| shader.Get_Secondary_Gradient() != ShaderClass::SECONDARY_GRADIENT_DISABLE) return;
	if (shader.Get_Src_Blend_Func() == ShaderClass::SRCBLEND_ONE && shader.Get_Dst_Blend_Func() == ShaderClass::DSTBLEND_ONE) {
		node.mode = DX8Modern::SPRITE_ADDITIVE;
	} else if (shader.Get_Src_Blend_Func() == ShaderClass::SRCBLEND_SRC_ALPHA && shader.Get_Dst_Blend_Func() == ShaderClass::DSTBLEND_ONE_MINUS_SRC_ALPHA) {
		node.mode = DX8Modern::SPRITE_ALPHA;
	} else {
		return;
	}

	unsigned char kind = POOL_SPRITE;
	if (material->Get_Lighting()) {
		// Lit by the colors of its material, by directional and point lights: what Pool_Light_Vertices computes.
		if (material->Get_Ambient_Color_Source() != VertexMaterialClass::MATERIAL || material->Get_Diffuse_Color_Source() != VertexMaterialClass::MATERIAL
			|| material->Get_Emissive_Color_Source() != VertexMaterialClass::MATERIAL) return;
		for (int i=0;i<4 && state.LightEnable[i];++i) {
			if (state.Lights[i].Type != D3DLIGHT_DIRECTIONAL && state.Lights[i].Type != D3DLIGHT_POINT) return;
		}
		kind = POOL_LIT;
	}

	D3DMATRIX identity;
	memset(&identity, 0, sizeof(identity));
	identity._11 = identity._22 = identity._33 = identity._44 = 1.0f;
	node.kind = kind;
	node.cull = shader.Get_Cull_Mode() == ShaderClass::CULL_MODE_ENABLE ? 1 : 0;
	node.transform = (memcmp(&state.world, &identity, sizeof(D3DMATRIX)) != 0 || memcmp(&state.view, &identity, sizeof(D3DMATRIX)) != 0) ? 1 : 0;
	node.class_bits = shader.Get_Bits() & ~(unsigned)(ShaderClass::MASK_SRCBLEND | ShaderClass::MASK_DSTBLEND | ShaderClass::MASK_CULLMODE);
	const TextureFilterClass& filter = static_cast<TextureClass*>(texture)->Get_Filter();
	node.sampler = (unsigned)filter.Get_U_Addr_Mode() | ((unsigned)filter.Get_V_Addr_Mode() << 4) | ((unsigned)filter.Get_Min_Filter() << 8)
		| ((unsigned)filter.Get_Mag_Filter() << 12) | ((unsigned)filter.Get_Mip_Mapping() << 16);
}

// The slots of the textures of the flush's sprites: the textures of the most triangles get them. The sprites of a
// texture without a slot are drawn as before.
static unsigned Pool_Slots()
{
	pool_textures.clear();
	for (unsigned node_id=0;node_id<overlapping_node_count;++node_id) {
		if (pool_nodes[node_id].kind == POOL_OTHER) continue;
		TextureBaseClass* texture = overlapping_nodes[node_id]->sorting_state.Textures[0];
		size_t t = 0;
		while (t < pool_textures.size() && pool_textures[t].texture != texture) ++t;
		if (t == pool_textures.size()) {
			PoolTextureStruct entry = { texture, 0 };
			pool_textures.push_back(entry);
		}
		pool_textures[t].polygons += overlapping_nodes[node_id]->polygon_count;
	}
	DX8Modern::TheStats.poolSpriteTextures += (unsigned)pool_textures.size();
	if (pool_textures.size() > DX8Modern::MAX_SPRITE_TEXTURES) {
		std::stable_sort(pool_textures.begin(), pool_textures.end(),
			[](const PoolTextureStruct& a, const PoolTextureStruct& b) { return a.polygons > b.polygons; });
		pool_textures.resize(DX8Modern::MAX_SPRITE_TEXTURES);
	}
	for (unsigned node_id=0;node_id<overlapping_node_count;++node_id) {
		if (pool_nodes[node_id].kind == POOL_OTHER) continue;
		TextureBaseClass* texture = overlapping_nodes[node_id]->sorting_state.Textures[0];
		for (size_t t = 0; t < pool_textures.size(); ++t) {
			if (pool_textures[t].texture == texture) {
				pool_nodes[node_id].slot = (unsigned char)t;
				break;
			}
		}
	}
	return (unsigned)pool_textures.size();
}

// The colors of the vertices of a lit node, as the fixed function of Direct3D lights them (web/device's shaders
// compute the same): the emissive color of the material, its ambient color times the ambient light, and for each
// light its ambient color times the light's and its diffuse color times the light's and the cosine to it, faded by
// the distance for a point light; the alpha is the material's. In the space of the world.
static void Pool_Light_Vertices(const RenderStateStruct& state, const VertexFormatXYZNDUV2* src, VertexFormatXYZNDUV2* dest, unsigned count, const float* ambient)
{
	const VertexMaterialClass* material = state.material;
	Vector3 m_diffuse, m_ambient, m_emissive;
	material->Get_Diffuse(&m_diffuse);
	material->Get_Ambient(&m_ambient);
	material->Get_Emissive(&m_emissive);
	float opacity = material->Get_Opacity();
	opacity = opacity < 0.0f ? 0.0f : (opacity > 1.0f ? 1.0f : opacity);
	const unsigned alpha = (unsigned)(opacity * 255.0f + 0.5f) << 24;

	const float base[3] = { m_emissive.X + m_ambient.X * ambient[0], m_emissive.Y + m_ambient.Y * ambient[1], m_emissive.Z + m_ambient.Z * ambient[2] };
	// The directions to the directional lights.
	int lights = 0;
	float to_light[4][3];
	while (lights < 4 && state.LightEnable[lights]) {
		const D3DLIGHT8& light = state.Lights[lights];
		const float length = sqrtf(light.Direction.x * light.Direction.x + light.Direction.y * light.Direction.y + light.Direction.z * light.Direction.z);
		const float scale = length > 0.0f ? -1.0f / length : 0.0f;
		to_light[lights][0] = light.Direction.x * scale;
		to_light[lights][1] = light.Direction.y * scale;
		to_light[lights][2] = light.Direction.z * scale;
		++lights;
	}

	const D3DMATRIX& w = state.world;
	for (unsigned v=0;v<count;++v) {
		const VertexFormatXYZNDUV2& in = src[v];
		float nx = in.nx * w.m[0][0] + in.ny * w.m[1][0] + in.nz * w.m[2][0];
		float ny = in.nx * w.m[0][1] + in.ny * w.m[1][1] + in.nz * w.m[2][1];
		float nz = in.nx * w.m[0][2] + in.ny * w.m[1][2] + in.nz * w.m[2][2];
		const float n2 = nx * nx + ny * ny + nz * nz;
		if (n2 > 0.0f) {
			const float scale = 1.0f / sqrtf(n2);
			nx *= scale; ny *= scale; nz *= scale;
		}
		float color[3] = { base[0], base[1], base[2] };
		for (int i=0;i<lights;++i) {
			const D3DLIGHT8& light = state.Lights[i];
			float lx = to_light[i][0], ly = to_light[i][1], lz = to_light[i][2];
			float attenuation = 1.0f;
			if (light.Type == D3DLIGHT_POINT) {
				const float px = in.x * w.m[0][0] + in.y * w.m[1][0] + in.z * w.m[2][0] + w.m[3][0];
				const float py = in.x * w.m[0][1] + in.y * w.m[1][1] + in.z * w.m[2][1] + w.m[3][1];
				const float pz = in.x * w.m[0][2] + in.y * w.m[1][2] + in.z * w.m[2][2] + w.m[3][2];
				lx = light.Position.x - px; ly = light.Position.y - py; lz = light.Position.z - pz;
				const float d = sqrtf(lx * lx + ly * ly + lz * lz);
				if (d > 0.0f) {
					lx /= d; ly /= d; lz /= d;
				} else {
					lx = 0.0f; ly = 0.0f; lz = 1.0f;
				}
				const float fade = light.Attenuation0 + light.Attenuation1 * d + light.Attenuation2 * d * d;
				attenuation = d > light.Range ? 0.0f : 1.0f / (fade > 1e-6f ? fade : 1e-6f);
			}
			float n_dot_l = nx * lx + ny * ly + nz * lz;
			if (n_dot_l < 0.0f) n_dot_l = 0.0f;
			color[0] += attenuation * (m_ambient.X * light.Ambient.r + m_diffuse.X * light.Diffuse.r * n_dot_l);
			color[1] += attenuation * (m_ambient.Y * light.Ambient.g + m_diffuse.Y * light.Diffuse.g * n_dot_l);
			color[2] += attenuation * (m_ambient.Z * light.Ambient.b + m_diffuse.Z * light.Diffuse.b * n_dot_l);
		}
		unsigned packed = alpha;
		for (int c=0;c<3;++c) {
			const float value = color[c] < 0.0f ? 0.0f : (color[c] > 1.0f ? 1.0f : color[c]);
			packed |= (unsigned)(value * 255.0f + 0.5f) << (16 - 8 * c);
		}
		dest[v].diffuse = packed;
	}
}

// The vertices of a sprite in the buffer of the pool's draw: lit if the node is, in the space of the camera, and each
// with the slot of the node's texture and its blending as its second texture coordinates.
static void Pool_Vertices(const SortingNodeStruct& state, const PoolNodeStruct& node, const D3DXMATRIX& world_view,
	const VertexFormatXYZNDUV2* src, VertexFormatXYZNDUV2* dest, const float* ambient)
{
	const unsigned count = state.vertex_count;
	if (node.kind == POOL_LIT) {
		Pool_Light_Vertices(state.sorting_state, src, dest, count, ambient);
	}
	if (node.transform) {
		const D3DXMATRIX& m = world_view;
		for (unsigned v=0;v<count;++v) {
			const float x = src[v].x, y = src[v].y, z = src[v].z;
			dest[v].x = x * m.m[0][0] + y * m.m[1][0] + z * m.m[2][0] + m.m[3][0];
			dest[v].y = x * m.m[0][1] + y * m.m[1][1] + z * m.m[2][1] + m.m[3][1];
			dest[v].z = x * m.m[0][2] + y * m.m[1][2] + z * m.m[2][2] + m.m[3][2];
		}
	}
	const float slot = (float)node.slot;
	const float mode = (float)node.mode;
	for (unsigned v=0;v<count;++v) {
		dest[v].u2 = slot;
		dest[v].v2 = mode;
	}
}

// Whether Direct3D would cull a triangle, by its winding on the screen. In the space of the camera; one that reaches
// behind the camera is kept.
static bool Pool_Culled(const VertexFormatXYZNDUV2& a, const VertexFormatXYZNDUV2& b, const VertexFormatXYZNDUV2& c, const D3DMATRIX& p, bool cull_clockwise)
{
	const VertexFormatXYZNDUV2* corner[3] = { &a, &b, &c };
	float sx[3], sy[3];
	for (int i=0;i<3;++i) {
		const float x = corner[i]->x, y = corner[i]->y, z = corner[i]->z;
		const float w = x * p.m[0][3] + y * p.m[1][3] + z * p.m[2][3] + p.m[3][3];
		if (!(w > 0.0f)) return false;
		sx[i] = (x * p.m[0][0] + y * p.m[1][0] + z * p.m[2][0] + p.m[3][0]) / w;
		sy[i] = (x * p.m[0][1] + y * p.m[1][1] + z * p.m[2][1] + p.m[3][1]) / w;
	}
	// With y up: counter-clockwise is positive. The screen's y goes down, which keeps what is clockwise to the eye.
	const float area = (sx[1] - sx[0]) * (sy[2] - sy[0]) - (sx[2] - sx[0]) * (sy[1] - sy[0]);
	return cull_clockwise ? area < 0.0f : area > 0.0f;
}

// ----------------------------------------------------------------------------

// TheSuperHackers @performance tedovichka 10/11/2026 The places of the nodes of a flush of the sorting pool in its
// buffers, and one node's vertices and the depths of its triangles into them, on any thread (WW3D::Parallel_For).
struct SortingPlaceStruct
{
	unsigned polygon;
	unsigned vertex;
};
struct SortingFlushContext
{
	VertexFormatXYZNDUV2 * dest_verts;
	TempIndexStruct * tis;
	const SortingPlaceStruct * places;
	// The sprites of the flush (null: none are drawn as such), the ambient light for the lit ones, and what culls.
	const PoolNodeStruct * pool;
	float ambient[3];
	D3DMATRIX projection;
	bool cull_clockwise;
	// The pool has more vertices than 16-bit indices reach: the triangles keep the indices of their own node.
	bool split;
};

// TheSuperHackers @bugfix tedovichka 31/12/2026 A flush with more vertices than 16-bit indices reach was written past
// the end of its vertex buffer: the count of the buffer is 16 bits too, and the buffer was made too small. Such a pool
// is made in memory and drawn in pieces, in the same order of depth, each with a vertex buffer of its own.
static const unsigned MAX_INDEXED_VERTICES = 65535;
static std::vector<VertexFormatXYZNDUV2> split_vertices;	// of all the nodes of the pool, by the places of the nodes
static std::vector<unsigned> piece_vertices;	// of those the ones that the piece uses, in the order of its first use
static std::vector<ShortVectorIStruct> piece_triangles;	// their indices among those

// The next piece, from the first of these triangles on: as many as fit into one vertex buffer and one index buffer.
static unsigned Take_Pool_Piece(const TempIndexStruct* tis, unsigned count, const SortingPlaceStruct* places)
{
	const unsigned short unused = 0xFFFF;
	static std::vector<unsigned short> piece_index;	// of each vertex of the pool in the piece
	if (piece_index.size() < split_vertices.size())
		piece_index.resize(split_vertices.size(), unused);
	piece_vertices.clear();
	piece_triangles.clear();
	auto index_of = [&](unsigned vertex) -> unsigned short {
		if (piece_index[vertex] == unused) {
			piece_index[vertex] = (unsigned short)piece_vertices.size();
			piece_vertices.push_back(vertex);
		}
		return piece_index[vertex];
	};
	count = std::min<unsigned>(count, MAX_INDEXED_VERTICES / 3);
	unsigned taken = 0;
	while (taken < count && piece_vertices.size() + 3 <= MAX_INDEXED_VERTICES) {
		const TempIndexStruct& triangle = tis[taken++];
		const unsigned first = places[triangle.idx].vertex;
		ShortVectorIStruct tri;
		tri.i = index_of(first + triangle.tri.i);
		tri.j = index_of(first + triangle.tri.j);
		tri.k = index_of(first + triangle.tri.k);
		piece_triangles.push_back(tri);
	}
	for (unsigned vertex : piece_vertices)
		piece_index[vertex] = unused;
	return taken;
}

void SortingRendererClass::Flush_Sorting_Node(int index, void * context)
{
	const SortingFlushContext & c = *static_cast<const SortingFlushContext *>(context);
	const unsigned node_id = (unsigned)index;
	SortingNodeStruct* state=overlapping_nodes[node_id];
	VertexFormatXYZNDUV2* src_verts=nullptr;
	SortingVertexBufferClass* vertex_buffer=static_cast<SortingVertexBufferClass*>(state->sorting_state.vertex_buffers[0]);
	WWASSERT(vertex_buffer);
	src_verts=vertex_buffer->VertexBuffer;
	WWASSERT(src_verts);
	src_verts+=state->sorting_state.vba_offset;
	src_verts+=state->sorting_state.index_base_offset;
	src_verts+=state->min_vertex_index;

	// If you have a crash in here and "dest_verts" points to illegal memory area,
	// it is because D3D is in illegal state, and the only known cure is rebooting.
	// This illegal state is usually caused by Quake3-engine powered games such as MOHAA.
	VertexFormatXYZNDUV2* placed_verts = c.dest_verts + c.places[node_id].vertex;
	memcpy(placed_verts, src_verts, sizeof(VertexFormatXYZNDUV2)*state->vertex_count);

	D3DXMATRIX d3d_mtx=(D3DXMATRIX&)state->sorting_state.world*(D3DXMATRIX&)state->sorting_state.view;
	const Matrix4x4& mtx=(const Matrix4x4&)d3d_mtx;

	// A sprite of the modern renderer: its vertices as the draw of sprites wants them.
	const PoolNodeStruct* sprite = c.pool != nullptr && c.pool[node_id].slot != POOL_NO_SLOT ? &c.pool[node_id] : nullptr;
	if (sprite != nullptr) {
		Pool_Vertices(*state, *sprite, d3d_mtx, src_verts, placed_verts, c.ambient);
	}

	unsigned short* indices=nullptr;
	SortingIndexBufferClass* index_buffer=static_cast<SortingIndexBufferClass*>(state->sorting_state.index_buffer);
	WWASSERT(index_buffer);
	indices=index_buffer->index_buffer;
	WWASSERT(indices);
	indices+=state->start_index;
	indices+=state->sorting_state.iba_offset;
	const unsigned first_index = c.split ? 0 : c.places[node_id].vertex;

	if (mtx[0][2] == 0.0f && mtx[1][2] == 0.0f && mtx[3][2] == 0.0f && mtx[2][2] == 1.0f) {
		// The common case for particle systems.
		for (int i=0;i<state->polygon_count;++i) {
			unsigned short idx1=indices[i*3]-state->min_vertex_index;
			unsigned short idx2=indices[i*3+1]-state->min_vertex_index;
			unsigned short idx3=indices[i*3+2]-state->min_vertex_index;
			WWASSERT(idx1<state->vertex_count);
			WWASSERT(idx2<state->vertex_count);
			WWASSERT(idx3<state->vertex_count);
			const VertexFormatXYZNDUV2 *v1 = src_verts + idx1;
			const VertexFormatXYZNDUV2 *v2 = src_verts + idx2;
			const VertexFormatXYZNDUV2 *v3 = src_verts + idx3;
			unsigned array_index=i+c.places[node_id].polygon;
			WWASSERT(array_index<overlapping_polygon_count);
			TempIndexStruct *tis_ptr = c.tis + array_index;
			tis_ptr->tri.i = idx1 + first_index;
			tis_ptr->tri.j = idx2 + first_index;
			tis_ptr->tri.k = idx3 + first_index;
			tis_ptr->idx = node_id;
			tis_ptr->z = (v1->z + v2->z + v3->z)/3.0f;
			DEBUG_ASSERTCRASH((! _isnan(tis_ptr->z) && _finite(tis_ptr->z)), ("Triangle has invalid center"));
		}
	} else {
		for (int i=0;i<state->polygon_count;++i) {
			unsigned short idx1=indices[i*3]-state->min_vertex_index;
			unsigned short idx2=indices[i*3+1]-state->min_vertex_index;
			unsigned short idx3=indices[i*3+2]-state->min_vertex_index;
			WWASSERT(idx1<state->vertex_count);
			WWASSERT(idx2<state->vertex_count);
			WWASSERT(idx3<state->vertex_count);
			const VertexFormatXYZNDUV2 *v1 = src_verts + idx1;
			const VertexFormatXYZNDUV2 *v2 = src_verts + idx2;
			const VertexFormatXYZNDUV2 *v3 = src_verts + idx3;
			unsigned array_index=i+c.places[node_id].polygon;
			WWASSERT(array_index<overlapping_polygon_count);
			TempIndexStruct *tis_ptr = c.tis + array_index;
			tis_ptr->tri.i = idx1 + first_index;
			tis_ptr->tri.j = idx2 + first_index;
			tis_ptr->tri.k = idx3 + first_index;
			tis_ptr->idx = node_id;
			tis_ptr->z = (mtx[0][2]*(v1->x + v2->x + v3->x) +
										mtx[1][2]*(v1->y + v2->y + v3->y) +
										mtx[2][2]*(v1->z + v2->z + v3->z))/3.0f + mtx[3][2];
			DEBUG_ASSERTCRASH((! _isnan(tis_ptr->z) && _finite(tis_ptr->z)), ("Triangle has invalid center"));
		}
	}

	// The draw of sprites culls nothing: the triangles of a sprite that Direct3D would cull lose their area here. The
	// particles face the camera, as their quads are made.
	if (sprite != nullptr && sprite->cull && sprite->kind == POOL_LIT) {
		const VertexFormatXYZNDUV2* verts = placed_verts - first_index;
		for (int i=0;i<state->polygon_count;++i) {
			TempIndexStruct *tis_ptr = c.tis + i + c.places[node_id].polygon;
			if (Pool_Culled(verts[tis_ptr->tri.i], verts[tis_ptr->tri.j], verts[tis_ptr->tri.k], c.projection, c.cull_clockwise)) {
				tis_ptr->tri.j = tis_ptr->tri.i;
				tis_ptr->tri.k = tis_ptr->tri.i;
			}
		}
	}

}

void SortingRendererClass::Flush_Sorting_Pool()
{
	if (!overlapping_node_count) return;

	SNAPSHOT_SAY(("SortingSystem - Flush"));

	// Fill dynamic index buffer with sorting index buffer vertices
	TempIndexStruct* tis=Get_Temp_Index_Array(overlapping_polygon_count);

	const bool split = overlapping_vertex_count > MAX_INDEXED_VERTICES;
	unsigned vertexAllocCount = overlapping_vertex_count;
	if (DynamicVBAccessClass::Get_Default_Vertex_Count() < DEFAULT_SORTING_VERTEX_COUNT)
		vertexAllocCount = DEFAULT_SORTING_VERTEX_COUNT;	//make sure that we force the DX8 dynamic vertex buffer to maximum size
	if (overlapping_vertex_count > vertexAllocCount)
		vertexAllocCount = overlapping_vertex_count;
	WWASSERT(split || DEFAULT_SORTING_VERTEX_COUNT == 1 || vertexAllocCount <= DEFAULT_SORTING_VERTEX_COUNT);
	// TheSuperHackers @feature tedovichka 16/11/2026 The modern renderer: which nodes are sprites, and the slots of
	// their textures, when the device draws sprites.
	const bool sprites = DX8Modern::Enabled(DX8Modern::FEATURE_SPRITES);
	unsigned slot_count = 0;
	if (sprites) {
		pool_nodes.resize(overlapping_node_count);
		for (unsigned node_id=0;node_id<overlapping_node_count;++node_id) {
			Pool_Node(overlapping_nodes[node_id]->sorting_state, pool_nodes[node_id]);
		}
		slot_count = Pool_Slots();
	}
	DX8Modern::Stats& stats = DX8Modern::TheStats;
	stats.poolNodes += overlapping_node_count;
	stats.poolPolygons += overlapping_polygon_count;

	std::optional<DynamicVBAccessClass> dyn_vb_access;
	static std::vector<SortingPlaceStruct> places;
	{
		std::optional<DynamicVBAccessClass::WriteLockClass> lock;
		VertexFormatXYZNDUV2* dest_verts;
		if (split) {
			split_vertices.resize(overlapping_vertex_count);
			dest_verts=split_vertices.data();
		} else {
			dyn_vb_access.emplace((unsigned)BUFFER_TYPE_DYNAMIC_DX8,dynamic_fvf_type,(unsigned short)vertexAllocCount/*overlapping_vertex_count*/);
			lock.emplace(&*dyn_vb_access);
			dest_verts=(VertexFormatXYZNDUV2 *)lock->Get_Formatted_Vertex_Array();
		}

		// TheSuperHackers @performance tedovichka 10/11/2026 The places of the nodes first, then each node's vertices and
		// the depths of its triangles into its places on the threads of the game's pool: 10% of the engine's thread in a
		// battle of bench-gfx-p17-v2. A node's indices are made relative to its old first vertex, which changes after.
		places.resize(overlapping_node_count);
		unsigned polygon_array_offset=0;
		unsigned vertex_array_offset=0;
		for (unsigned node_id=0;node_id<overlapping_node_count;++node_id) {
			places[node_id].polygon=polygon_array_offset;
			places[node_id].vertex=vertex_array_offset;
			polygon_array_offset+=overlapping_nodes[node_id]->polygon_count;
			vertex_array_offset+=overlapping_nodes[node_id]->vertex_count;
		}
		SortingFlushContext context;
		context.dest_verts = dest_verts;
		context.tis = tis;
		context.places = places.data();
		context.pool = slot_count != 0 ? pool_nodes.data() : nullptr;
		// The ambient light that Direct3D would light the lit nodes with: the one that is set as the pool is flushed.
		const unsigned ambient = DX8Wrapper::Get_DX8_Render_State(D3DRS_AMBIENT);
		context.ambient[0] = ((ambient >> 16) & 0xFF) / 255.0f;
		context.ambient[1] = ((ambient >> 8) & 0xFF) / 255.0f;
		context.ambient[2] = (ambient & 0xFF) / 255.0f;
		DX8Wrapper::_Get_DX8_Transform(D3DTS_PROJECTION, context.projection);
		context.cull_clockwise = !ShaderClass::Is_Backface_Culling_Inverted();
		context.split = split;
		if (overlapping_node_count >= 16)
			WW3D::Parallel_For((int)overlapping_node_count, &Flush_Sorting_Node, &context);
		else
			for (unsigned node_id=0;node_id<overlapping_node_count;++node_id)
				Flush_Sorting_Node((int)node_id, &context);
		for (unsigned node_id=0;node_id<overlapping_node_count;++node_id)
			overlapping_nodes[node_id]->min_vertex_index=places[node_id].vertex;
	}

	Sort_By_Depth(tis, overlapping_polygon_count);

	// The textures of the slots, as TextureClass::Apply would give them to a stage.
	IDirect3DBaseTexture8* slot_textures[DX8Modern::MAX_SPRITE_TEXTURES];
	for (unsigned t=0;t<slot_count;++t) {
		TextureBaseClass* texture = pool_textures[t].texture;
		if (!texture->Is_Initialized())
			texture->Init();
		slot_textures[t] = texture->Peek_D3D_Base_Texture();
	}
	if (slot_count != 0) {
		for (unsigned node_id=0;node_id<overlapping_node_count;++node_id) {
			const PoolNodeStruct& node = pool_nodes[node_id];
			if (node.kind == POOL_OTHER) {
				stats.poolOther++;
			} else if (node.slot == POOL_NO_SLOT) {
				stats.poolNoSlot += overlapping_nodes[node_id]->polygon_count;
			} else if (node.kind == POOL_LIT) {
				stats.poolLitVertices += overlapping_nodes[node_id]->vertex_count;
			}
		}
	}

	// TheSuperHackers @fix stephanmeesters 10/06/2026
	// Split rendering into chunks to prevent a crash when exceeding the 16-bit index buffer limit.
	constexpr const unsigned MAX_INDEX_CHUNK = 65535;
	unsigned chunkOffset = 0;
	while (chunkOffset < overlapping_polygon_count)
	{
		unsigned chunkCount = overlapping_polygon_count - chunkOffset;
		if (chunkCount * 3 > MAX_INDEX_CHUNK) {
			chunkCount = MAX_INDEX_CHUNK / 3;
		}
		if (split) {
			chunkCount = Take_Pool_Piece(tis + chunkOffset,chunkCount,places.data());
			dyn_vb_access.reset();	// the vertices of the piece before
			dyn_vb_access.emplace((unsigned)BUFFER_TYPE_DYNAMIC_DX8,dynamic_fvf_type,(unsigned short)piece_vertices.size());
			DynamicVBAccessClass::WriteLockClass lock(&*dyn_vb_access);
			VertexFormatXYZNDUV2* dest_verts=(VertexFormatXYZNDUV2 *)lock.Get_Formatted_Vertex_Array();
			for (size_t v=0;v<piece_vertices.size();++v)
				dest_verts[v]=split_vertices[piece_vertices[v]];
		}
		const unsigned chunkEnd = chunkOffset + chunkCount;

		DynamicIBAccessClass dyn_ib_access(BUFFER_TYPE_DYNAMIC_DX8,chunkCount*3);
		{
			DynamicIBAccessClass::WriteLockClass lock(&dyn_ib_access);
			ShortVectorIStruct* sorted_polygon_index_array=(ShortVectorIStruct*)lock.Get_Index_Array();

			for (unsigned a=0;a<chunkCount;++a) {
				sorted_polygon_index_array[a]=split ? piece_triangles[a] : tis[chunkOffset + a].tri;
			}
		}

		// Set index buffer and render!

		DX8Wrapper::Set_Index_Buffer(dyn_ib_access,0); // Override with this buffer (do something to prevent need for this!)
		DX8Wrapper::Set_Vertex_Buffer(*dyn_vb_access); // Override with this buffer (do something to prevent need for this!)

		DX8Wrapper::Apply_Render_State_Changes();

		// A run: triangles that follow each other in the order of depth and are one draw. Sprites of one class, whatever
		// their textures and blending (the modern renderer), or nodes of one render state.
		auto is_sprite = [&](unsigned id) -> bool {
			return slot_count != 0 && pool_nodes[id].slot != POOL_NO_SLOT;
		};
		auto same_run = [&](unsigned a, unsigned b) -> bool {
			const bool sprite_a = is_sprite(a);
			if (sprite_a != is_sprite(b))
				return false;
			if (sprite_a)
				return pool_nodes[a].class_bits == pool_nodes[b].class_bits && pool_nodes[a].sampler == pool_nodes[b].sampler;
			return Same_Render_State(overlapping_nodes[a]->sorting_state,overlapping_nodes[b]->sorting_state);
		};
		auto draw_run = [&](unsigned id, unsigned first_polygon, unsigned polygons, unsigned first_vertex, unsigned end_vertex) {
			if (split) {
				first_vertex=0;	// the vertices of a node are anywhere in the piece
				end_vertex=(unsigned)piece_vertices.size();
			}
			SortingNodeStruct* state=overlapping_nodes[id];
			stats.poolRuns++;
			if (is_sprite(id)) {
				// The state of a sprite of the run, but the blending and the culling, which are the draw's own; no
				// lights (the pool lit what was lit) and no transforms (its vertices are in the space of the camera).
				ShaderClass shader = state->sorting_state.shader;
				shader.Set_Src_Blend_Func(ShaderClass::SRCBLEND_ONE);
				shader.Set_Dst_Blend_Func(ShaderClass::DSTBLEND_ONE_MINUS_SRC_ALPHA);
				shader.Set_Cull_Mode(ShaderClass::CULL_MODE_DISABLE);
				DX8Wrapper::Set_Shader(shader);
				if (pool_material == nullptr)
					pool_material = VertexMaterialClass::Get_Preset(VertexMaterialClass::PRELIT_DIFFUSE);
				DX8Wrapper::Set_Material(pool_material);
				DX8Wrapper::Set_Texture(0,state->sorting_state.Textures[0]);
				for (int i=1;i<DX8Wrapper::Get_Current_Caps()->Get_Max_Textures_Per_Pass();++i)
					DX8Wrapper::Set_Texture(i,nullptr);
				D3DMATRIX identity;
				memset(&identity, 0, sizeof(identity));
				identity._11 = identity._22 = identity._33 = identity._44 = 1.0f;
				DX8Wrapper::_Set_DX8_Transform(D3DTS_WORLD,identity);
				DX8Wrapper::_Set_DX8_Transform(D3DTS_VIEW,identity);
				DX8Wrapper::Draw_Sprites(first_polygon*3,polygons,first_vertex,end_vertex-first_vertex,slot_textures,slot_count);
				stats.poolSpriteDraws++;
				stats.poolSpritePolygons += polygons;
			} else {
				Apply_Render_State(state->sorting_state);
				DX8Wrapper::Draw_Triangles(first_polygon*3,polygons,first_vertex,end_vertex-first_vertex);
			}
		};

		unsigned count_to_render=1;
		unsigned start_index=0;
		unsigned node_id=tis[chunkOffset].idx;
		// The vertices of the nodes of the run.
		unsigned run_first_vertex=overlapping_nodes[node_id]->min_vertex_index;
		unsigned run_end_vertex=run_first_vertex+overlapping_nodes[node_id]->vertex_count;
		for (unsigned i=chunkOffset + 1;i<chunkEnd;++i) {
			if (node_id!=tis[i].idx) {
				SortingNodeStruct* next=overlapping_nodes[tis[i].idx];
				if (same_run(node_id,tis[i].idx)) {
					node_id=tis[i].idx;
					run_first_vertex=std::min<unsigned>(run_first_vertex,next->min_vertex_index);
					run_end_vertex=std::max<unsigned>(run_end_vertex,next->min_vertex_index+next->vertex_count);
				}
				else {
					draw_run(node_id,start_index,count_to_render,run_first_vertex,run_end_vertex);

					count_to_render=0;
					start_index=i - chunkOffset;
					node_id=tis[i].idx;
					run_first_vertex=next->min_vertex_index;
					run_end_vertex=run_first_vertex+next->vertex_count;
				}
			}
			count_to_render++;	//keep track of number of polygons of same kind
		}

		// Render any remaining polygons...
		if (count_to_render) {
			draw_run(node_id,start_index,count_to_render,run_first_vertex,run_end_vertex);
		}

		chunkOffset += chunkCount;
	}

	// Release all references and return nodes back to the clean list for the frame...
	for (unsigned node_id=0;node_id<overlapping_node_count;++node_id) {
		SortingNodeStruct* state=overlapping_nodes[node_id];
		Release_Refs(state);
		clean_list.push_back(state);
	}
	overlapping_node_count=0;
	overlapping_polygon_count=0;
	overlapping_vertex_count=0;

	SNAPSHOT_SAY(("SortingSystem - Done flushing"));

}

// ----------------------------------------------------------------------------

void SortingRendererClass::Flush()
{
	WWPROFILE("SortingRenderer::Flush");
	Matrix4x4 old_view;
	Matrix4x4 old_world;
	DX8Wrapper::Get_Transform(D3DTS_VIEW,old_view);
	DX8Wrapper::Get_Transform(D3DTS_WORLD,old_world);

	std::stable_sort(sorted_list.begin(), sorted_list.end(), Sort_By_Center);

	// TheSuperHackers @perf stephanmeesters 04/07/2026
	// Splice nodes that have no bounding information (Z=0.0) at the correct location into the sorted list.
	SortingNodeStructList::iterator node = sorted_list.begin();
	while (node != sorted_list.end() && (*node)->transformed_center.Z > 0.0f) {
		++node;
	}
	sorted_list.insert(node, unsorted_list.begin(), unsorted_list.end());
	unsorted_list.clear();

	for (size_t listed=0;listed<sorted_list.size();++listed) {
		SortingNodeStruct* state = sorted_list[listed];

		if ((state->sorting_state.index_buffer_type==BUFFER_TYPE_SORTING || state->sorting_state.index_buffer_type==BUFFER_TYPE_DYNAMIC_SORTING) &&
			(state->sorting_state.vertex_buffer_types[0]==BUFFER_TYPE_SORTING || state->sorting_state.vertex_buffer_types[0]==BUFFER_TYPE_DYNAMIC_SORTING)) {
			Insert_To_Sorting_Pool(state);
		}
		else {
			DX8Wrapper::Set_Render_State(state->sorting_state);
			DX8Wrapper::Draw_Triangles(state->start_index,state->polygon_count,state->min_vertex_index,state->vertex_count);
			DX8Wrapper::Release_Render_State();
			Release_Refs(state);
			clean_list.push_back(state);
		}
	}
	sorted_list.clear();

	bool old_enable=DX8Wrapper::_Is_Triangle_Draw_Enabled();
	DX8Wrapper::_Enable_Triangle_Draw(_EnableTriangleDraw);
	Flush_Sorting_Pool();
	DX8Wrapper::_Enable_Triangle_Draw(old_enable);

	DX8Wrapper::Set_Index_Buffer(nullptr,0);
	DX8Wrapper::Set_Vertex_Buffer(nullptr);
	total_sorting_vertices=0;

	DynamicIBAccessClass::_Reset(false);
	DynamicVBAccessClass::_Reset(false);


	DX8Wrapper::Set_Transform(D3DTS_VIEW,old_view);
	DX8Wrapper::Set_Transform(D3DTS_WORLD,old_world);

}

// ----------------------------------------------------------------------------

void SortingRendererClass::Deinit()
{
	//
	//	Flush the sorted list
	//
	while (!sorted_list.empty()) {
		delete sorted_list.back();
		sorted_list.pop_back();
	}

	//
	//	Flush the unsorted list
	//
	while (!unsorted_list.empty()) {
		delete unsorted_list.back();
		unsorted_list.pop_back();
	}

	//
	//	Flush the clean list
	//
	while (!clean_list.empty()) {
		delete clean_list.back();
		clean_list.pop_back();
	}

	delete[] temp_index_array;
	temp_index_array=nullptr;
	temp_index_array_count=0;
	REF_PTR_RELEASE(pool_material);
}
