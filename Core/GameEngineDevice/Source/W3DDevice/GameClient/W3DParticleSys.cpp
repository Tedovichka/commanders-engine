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

////////////////////////////////////////////////////////////////////////////////
//																																						//
//  (c) 2001-2003 Electronic Arts Inc.																				//
//																																						//
////////////////////////////////////////////////////////////////////////////////

// W3DParticleSys.cpp
// W3D Particle System implementation
// Author: Michael S. Booth, November 2001

#include "Common/GlobalData.h"
#include "GameClient/Color.h"
#include "W3DDevice/GameClient/W3DParticleSys.h"
#include "W3DDevice/GameClient/W3DAssetManager.h"
#include "W3DDevice/GameClient/W3DDisplay.h"
#include "W3DDevice/GameClient/HeightMap.h"
#include "W3DDevice/GameClient/W3DSmudge.h"
#include "W3DDevice/GameClient/W3DSnow.h"
#include "W3DDevice/GameClient/W3DTerrainParticles.h"
#include "WW3D2/camera.h"
#include <vector>


//------------------------------------------------------------------------------ Performance Timers
//#include "Common/PerfMetrics.h"
//#include "Common/PerfTimer.h"

//-------------------------------------------------------------------------------------------------


W3DParticleSystemManager::W3DParticleSystemManager()
{
	// The particles move for a frame in the walk of doParticles.
	m_drawsInWalk = TRUE;
	m_batchParticleAlignment = ParticleSystemInfo::PARTICLE_ALIGNMENT_BILLBOARD;
	m_batchShaderType = ParticleSystemInfo::INVALID_SHADER;
	m_batchFlipbookGridLog2 = 0;

	m_pointGroup = nullptr;
	m_streakLine = nullptr;
	m_terrainParticles = nullptr;
	m_posBuffer = nullptr;
	m_RGBABuffer = nullptr;
	m_sizeBuffer = nullptr;
	m_angleBuffer = nullptr;
	m_frameBuffer = nullptr;
	m_readyToRender = false;

	m_onScreenParticleCount = 0;

	m_pointGroup = NEW PointGroupClass();
	//m_streakLine = nullptr;
	m_streakLine = NEW StreakLineClass();
	m_terrainParticles = NEW W3DTerrainParticles();

	m_posBuffer = NEW_REF( ShareBufferClass<Vector3>, (MAX_POINTS_PER_GROUP, "W3DParticleSystemManager::m_posBuffer") );
	m_RGBABuffer = NEW_REF( ShareBufferClass<Vector4>, (MAX_POINTS_PER_GROUP, "W3DParticleSystemManager::m_RGBABuffer") );
	m_sizeBuffer = NEW_REF( ShareBufferClass<float>, (MAX_POINTS_PER_GROUP, "W3DParticleSystemManager::m_sizeBuffer") );
	m_angleBuffer = NEW_REF( ShareBufferClass<uint8>, (MAX_POINTS_PER_GROUP, "W3DParticleSystemManager::m_angleBuffer") );
	m_frameBuffer = NEW_REF( ShareBufferClass<uint8>, (MAX_POINTS_PER_GROUP, "W3DParticleSystemManager::m_frameBuffer") );
}

W3DParticleSystemManager::~W3DParticleSystemManager()
{
	delete m_pointGroup;

//	W3DDisplay::m_3DScene->Remove_Render_Object( m_streakLine );

	if (m_streakLine)
	{
		REF_PTR_RELEASE(m_streakLine);
	}

	delete m_terrainParticles;
	m_terrainParticles = nullptr;

	REF_PTR_RELEASE(m_posBuffer);
	REF_PTR_RELEASE(m_RGBABuffer);
	REF_PTR_RELEASE(m_sizeBuffer);
	REF_PTR_RELEASE(m_angleBuffer);
	REF_PTR_RELEASE(m_frameBuffer);
}

/**
 * Hack because DoParticles is called from Flush(), which is called
 * multiple times per frame.  We only want to render once.
 * @todo Clean up the flag/Flush hack.
 */
void W3DParticleSystemManager::queueParticleRender()
{
	m_readyToRender = true;
}

/**
 * Nasty hack to render particles last. Called directly by WW3D::Flush()
 */
void DoParticles( RenderInfoClass &rinfo )
{
	if (TheParticleSystemManager)
		TheParticleSystemManager->doParticles(rinfo);
}

// What the buffers of the point group take of a particle in view.
namespace
{
struct VisibleParticle
{
	Real x, y, z;
	Real size;
	Real red, green, blue, alpha;
	unsigned int personality;
	uint8 angle;
	uint8 frame;
};
}

void W3DParticleSystemManager::doParticles(RenderInfoClass &rinfo)
{

	if (m_readyToRender == false)
		return;

	// external mechanism must tell us when it's OK to render again...
	m_readyToRender = false;

	//reset each frame
	/// @todo lorenzen sez: this should be debug only:
	m_onScreenParticleCount = 0;

 	const FrustumClass & frustum = rinfo.Camera.Get_Frustum();
	AABoxClass bbox;

	//Get a bounding box around our visible universe.  Bounded by terrain and the sky
	//so much tighter fitting volume than what's actually visible.  This will cull
	//particles falling under the ground.

 	TheTerrainRenderObject->getMaximumVisibleBox(frustum, &bbox, TRUE);
	m_currentBoundingBox = bbox;

	//@todo lorenzen sez: put these in registers for sure
	Real bcX = bbox.Center.X;
	Real bcY = bbox.Center.Y;
	Real bcZ = bbox.Center.Z;
	Real beX = bbox.Extent.X;
	Real beY = bbox.Extent.Y;
	Real beZ = bbox.Extent.Z;

	unsigned int personalities[MAX_POINTS_PER_GROUP];


	m_fieldParticleCount = 0;

	const Bool drawSmudge = TheSmudgeManager && TheSmudgeManager->getHardwareSupport() && TheGlobalData->m_useHeatEffects;

	if (drawSmudge)
	{
		TheSmudgeManager->resetDraw();
	}

	// Number of particles/points being rendered.
	UnsignedInt pointCount = 0;

	// The place of the light is the way it shines: the sun stands on the other side.
	const Matrix3D &cameraTransform = rinfo.Camera.Get_Transform();
	const Vector3 cameraRight = cameraTransform.Get_X_Vector();
	const Vector3 towardsCamera = cameraTransform.Get_Z_Vector();
	const Coord3D &sunShines = TheGlobalData->m_terrainLightPos[0];
	Particle::noteSunOnRight(cameraRight.X * sunShines.x + cameraRight.Y * sunShines.y + cameraRight.Z * sunShines.z < 0.0f);

	// TheSuperHackers @performance tedovichka 17/11/2026 The systems that have particles, in the order of the list of all
	// of them: four systems of five of a battle have none, and were read from memory in every frame to find that out.
	const Real moveBy = takeDrawTimeScale();
	const ParticleSystemManager::ParticleSystemVector &particleSysList = TheParticleSystemManager->getSystemsWithParticles();
	for (size_t sysIndex = 0; sysIndex < particleSysList.size(); ++sysIndex)
	{
		ParticleSystem *sys = particleSysList[sysIndex];

		// TheSuperHackers @performance tedovichka 17/11/2026 The motion of the particles for this frame
		// (ParticleSystemManager::draw) in this walk of them: one read of each particle from memory, not two. A system
		// that this walk leaves out moves here.
		if (moveBy > 0.0f && sys->isUsingDrawables())
			sys->draw(moveBy);
		const Bool moves = moveBy > 0.0f && sys->friend_drawsNow();

		// only look at particle/point style systems
		if (sys->isUsingDrawables())
			continue;

		// TheSuperHackers @performance Mauller 16/08/2026 Skip processing particle system if no particles are in view.
		// TheSuperHackers @performance tedovichka 16/11/2026 One walk of the particles of a system, not two: what the
		// buffers below take of each particle in view is noted here, while the particle is at hand. The particles are
		// objects of a list, a few hundred bytes each, and the second walk read them all again from memory (the two
		// walks were 3.8% of the engine's thread in a battle).
		static std::vector<VisibleParticle> visible;
		visible.clear();
		const UnsignedInt flipbookGridLog2 = sys->getTemplate()->getFlipbookGridLog2();
		const Bool flipbookTurns = flipbookGridLog2 != 0 && sys->isUsingParticles()
			&& (sys->getShaderType() == ParticleSystemInfo::ALPHA || sys->getShaderType() == ParticleSystemInfo::ADDITIVE);
		for (Particle* vp = sys->getFirstParticle(); vp; vp = vp->m_systemNext)
		{
			if (moves)
				vp->draw(moveBy);
			const Coord3D* pos = vp->getPosition();
			const Real psize = vp->getSize();

			//Test if particle is at the screen or terrain edges.
			if (WWMath::Fabsf_Legacy(pos->x - bcX) > (beX + psize) ||
				WWMath::Fabsf_Legacy(pos->y - bcY) > (beY + psize) ||
				WWMath::Fabsf_Legacy(pos->z - bcZ) > (beZ + psize))
			{
				vp->setIsCulled(true);
				continue;
			}

			vp->setIsCulled(false);
			VisibleParticle seen;
			seen.x = pos->x;
			seen.y = pos->y;
			seen.z = pos->z;
			seen.size = psize;
			const RGBColor *seenColor = vp->getColor();
			seen.red = seenColor->red;
			seen.green = seenColor->green;
			seen.blue = seenColor->blue;
			seen.alpha = vp->getAlpha();
			seen.angle = (uint8)(vp->getAngle() * 255.0f / (2.0f * PI));
			seen.personality = vp->getPersonality();
			seen.frame = 0;
			if (flipbookGridLog2 != 0)
			{
				// TheSuperHackers @feature tedovichka 29/12/2026 A flipbook turns from a picture into the next: the next one is
				// drawn over the first, with weights that leave the particle as thick as it is.
				const Particle::FlipbookMoment moment = vp->getFlipbookMoment();
				const uint8 mirrored = vp->isFlipbookMirrored() && flipbookGridLog2 < 4 ? static_cast<uint8>(PointGroupClass::FRAME_MIRRORED) : 0;
				seen.frame = moment.frame | mirrored;
				if (flipbookTurns && moment.next != moment.frame && moment.turned > 0.95f)
					seen.frame = moment.next | mirrored;
				else if (flipbookTurns && moment.next != moment.frame && moment.turned > 0.05f)
				{
					VisibleParticle next = seen;
					next.frame = moment.next | mirrored;
					// the sort by depth is to leave it over the first
					next.x += towardsCamera.X * 0.05f;
					next.y += towardsCamera.Y * 0.05f;
					next.z += towardsCamera.Z * 0.05f;
					if (sys->getShaderType() == ParticleSystemInfo::ADDITIVE)
					{
						const Real left = 1.0f - moment.turned;
						seen.red *= left;
						seen.green *= left;
						seen.blue *= left;
						next.red *= moment.turned;
						next.green *= moment.turned;
						next.blue *= moment.turned;
					}
					else
					{
						next.alpha = seen.alpha * moment.turned;
						seen.alpha = seen.alpha * (1.0f - moment.turned) / (1.0f - next.alpha);
					}
					visible.push_back(seen);
					seen = next;
				}
			}
			visible.push_back(seen);
		}

		// Particle system has no particles on screen
		if (visible.empty())
			continue;

		// Handle smudge type particles
		if (sys->isUsingSmudge())
		{
			if (!drawSmudge)
				continue;

			for (Particle *p = sys->getFirstParticle(); p; p = p->m_systemNext)
			{
				if (p->isCulled())
					continue;

				if (Smudge *smudge = TheSmudgeManager->findSmudge(p))
				{
					// The particle is in view. Draw the smudge!
					smudge->m_draw = true;
				}
			}
			continue;
		}

		// TheSuperHackers @performance Ronin/Mauller 09/08/2026 Implement batched rendering for similar particles.
		// Particles with the same properties will now be batched onto a single texture surface before being drawn.
		// If a different particle type appears before the batch is filled, the previous batch will be drawn first.
		RefCountPtr<TextureClass> texture;
		texture.Assign_No_Add_Ref(W3DDisplay::m_assetManager->Get_Texture(sys->getParticleTypeName().str()));

		const Bool canBatch = sys->isUsingParticles();
		const Bool batchDone = finishedBatch(*sys, texture);
		if (!canBatch || batchDone)
		{
			flushParticleBatch(rinfo, pointCount);
		}

		// setup a new particle batch texture if prior batch was flushed.
		if (canBatch && m_batchTexture == nullptr)
		{
			initializeBatch(*sys, texture);
		}

		UnsignedInt startCount = pointCount;

		// build W3D particle buffer
		Vector3 *posArray = m_posBuffer->Get_Array();
		Real *sizeArray = m_sizeBuffer->Get_Array();
		Vector4 *RGBAArray = m_RGBABuffer->Get_Array();
		uint8 *angleArray = m_angleBuffer->Get_Array();
		uint8 *frameArray = m_frameBuffer->Get_Array();
		const Int fieldParticle = ( sys->getPriority() == AREA_EFFECT && sys->isFieldParticle() );

		//set-up all the per-particle
		for (size_t seenIndex = 0; seenIndex < visible.size(); ++seenIndex)
		{
			const VisibleParticle &seen = visible[seenIndex];

			m_fieldParticleCount += fieldParticle;

			//@todo lorenzen sez: use pointer arithmetic for these arrays
			personalities[pointCount] = seen.personality;

			posArray[pointCount].X = seen.x;
			posArray[pointCount].Y = seen.y;
			posArray[pointCount].Z = seen.z;

			sizeArray[pointCount] = seen.size;

			RGBAArray[pointCount].X = seen.red;
			RGBAArray[pointCount].Y = seen.green;
			RGBAArray[pointCount].Z = seen.blue;
			RGBAArray[pointCount].W = seen.alpha;

			angleArray[pointCount] = seen.angle;
			frameArray[pointCount] = seen.frame;

			if (++pointCount == MAX_POINTS_PER_GROUP)
			{
				if (!canBatch)
				{
					break;
				}

				// TheSuperHackers @info The Buffer is full mid-system so draw what we have and carry on with the SAME system.
				// This prevents particles being dropped. Bank the stats first as the flush resets count to 0.
				m_onScreenParticleCount += (pointCount - startCount);
				flushParticleBatch(rinfo, pointCount);
				initializeBatch(*sys, texture);
				startCount = 0;
			}
		}

		if (pointCount == startCount)
		{
			continue;	//this system has no particles to render
		}

		const UnsignedInt volumeParticleDepth = sys->getVolumeParticleDepth();

		// Handle drawing streak type particles.
		if ( sys->isUsingStreak() && (pointCount >= 2) )
		{
			m_streakLine->Reset_Line();

			m_streakLine->Set_Texture( texture.Peek() );
			switch( sys->getShaderType() )
			{
				case ParticleSystemInfo::ADDITIVE:
					m_streakLine->Set_Shader( ShaderClass::_PresetAdditiveSpriteShader );
					break;
				case ParticleSystemInfo::ALPHA:
					m_streakLine->Set_Shader( ShaderClass::_PresetAlphaSpriteShader );
					break;
				case ParticleSystemInfo::ALPHA_TEST:
					m_streakLine->Set_Shader( ShaderClass::_PresetATestSpriteShader );
					break;
				case ParticleSystemInfo::MULTIPLY:
					m_streakLine->Set_Shader( ShaderClass::_PresetMultiplicativeSpriteShader );
					break;
			}

			//UPDATE THE STREAK'S ARRAYS
			m_streakLine->Set_LocsWidthsColors(
				pointCount,
				m_posBuffer->Get_Array(),
				m_sizeBuffer->Get_Array(),
				m_RGBABuffer->Get_Array(),
				&personalities[0]
				);

			//WWASSERT( m_streakLine->Get_Num_Points() == pointCount );

			// This is the happy place for this!
			RGBAArray[0].X = 0;//eliminates the scissor edge on the trailing edge of the streak
			RGBAArray[0].Y = 0;
			RGBAArray[0].Z = 0;
			RGBAArray[0].W = 0;


			//RENDER STREAK!
			m_streakLine->Render( rinfo );
			m_onScreenParticleCount += (pointCount - startCount);
			pointCount = startCount;
		}
		// Handle lone streak type particles by drawing them as regular particles.
		else if (sys->isUsingStreak() && (pointCount == 1))
		{
			m_onScreenParticleCount += (pointCount - startCount);
			initializeBatch(*sys, texture);
			flushParticleBatch(rinfo, pointCount);
			startCount = 0;
		}
		// Handle volumetric type particle systems.
		else if( sys->isUsingVolumeParticles() && volumeParticleDepth > DEFAULT_VOLUME_PARTICLE_DEPTH )
		{
			m_pointGroup->Set_Texture( texture.Peek() );
			m_pointGroup->Set_Flag( PointGroupClass::TRANSFORM, true );	// transform to screen space

			switch( sys->getShaderType() )
			{
				case ParticleSystemInfo::ADDITIVE:
					m_pointGroup->Set_Shader( ShaderClass::_PresetAdditiveSpriteShader );
					break;
				case ParticleSystemInfo::ALPHA:
					m_pointGroup->Set_Shader( ShaderClass::_PresetAlphaSpriteShader );
					break;
				case ParticleSystemInfo::ALPHA_TEST:
					m_pointGroup->Set_Shader( ShaderClass::_PresetATestSpriteShader );
					break;
				case ParticleSystemInfo::MULTIPLY:
					m_pointGroup->Set_Shader( ShaderClass::_PresetMultiplicativeSpriteShader );
					break;
			}

			/// @todo Use both QUADS and TRIS for particles
			m_pointGroup->Set_Point_Mode( PointGroupClass::QUADS );
			m_pointGroup->Set_Arrays( m_posBuffer, m_RGBABuffer, nullptr, m_sizeBuffer, m_angleBuffer,
				flipbookGridLog2 != 0 ? m_frameBuffer : nullptr, pointCount );
			m_pointGroup->Set_Frame_Row_Column_Count_Log2( static_cast<unsigned char>( flipbookGridLog2 ) );
			m_pointGroup->Set_Frame_Mirror( true );
			m_pointGroup->Set_Billboard(sys->getParticleAlignment() == ParticleSystemInfo::PARTICLE_ALIGNMENT_BILLBOARD);

			m_pointGroup->Set_Point_Frame( 0 );

			m_pointGroup->RenderVolumeParticle( rinfo, volumeParticleDepth);
			m_onScreenParticleCount += (pointCount - startCount);
			pointCount = startCount;
		}


		/// @todo lorenzen sez: this should be debug only:
		//add particle count to total
		m_onScreenParticleCount += (pointCount - startCount);

	/*
		// draw the wind vector for this particle system on the screen
		UnsignedInt width = TheDisplay->getWidth();
		UnsignedInt height = TheDisplay->getHeight();
		Coord3D worldStart, worldEnd;
		ICoord2D pixelStart, pixelEnd;
		sys->getPosition( &worldStart );
		worldEnd.x = Cos( sys->getWindAngle() ) * 50.0f + worldStart.x;
		worldEnd.y = Sin( sys->getWindAngle() ) * 50.0f + worldStart.y;
		worldEnd.z = worldStart.z;
		TheTacticalView->worldToScreen( &worldStart, &pixelStart );
		TheTacticalView->worldToScreen( &worldEnd, &pixelEnd );
		Color colorStart = GameMakeColor( 255, 255, 255, 255 );
		Color colorEnd = GameMakeColor( 255, 128, 128, 255 );
		TheDisplay->drawLine( pixelStart.x, pixelStart.y, pixelEnd.x, pixelEnd.y, 1.0f, colorStart, colorEnd );
	*/


	}

	// TheSuperHackers @info Flush the last batch if one is pending.
	flushParticleBatch(rinfo, pointCount);

		/// @todo lorenzen sez: this should be debug only:
	TheParticleSystemManager->setOnScreenParticleCount(m_onScreenParticleCount);

	//Draw any particles belonging to weather effects
	if (TheSnowManager)
		((W3DSnowManager *)TheSnowManager)->render(rinfo);

	//Now process screen smudges which are particles that distort the background behind them.
	if(TheSmudgeManager)
	{
		((W3DSmudgeManager *)TheSmudgeManager)->render(rinfo);
	}
}

Bool W3DParticleSystemManager::finishedBatch(const ParticleSystem& system, const RefCountPtr<TextureClass>& texture)
{
	return texture.Peek() != m_batchTexture.Peek() ||
		system.getShaderType() != m_batchShaderType ||
		system.getTemplate()->getFlipbookGridLog2() != m_batchFlipbookGridLog2 ||
		system.getParticleAlignment() != m_batchParticleAlignment;
}

void W3DParticleSystemManager::initializeBatch(const ParticleSystem& system, const RefCountPtr<TextureClass>& texture)
{
	m_batchTexture = texture;
	m_batchShaderType = system.getShaderType();
	m_batchFlipbookGridLog2 = system.getTemplate()->getFlipbookGridLog2();
	m_batchParticleAlignment = system.getParticleAlignment();
}

void W3DParticleSystemManager::flushParticleBatch(RenderInfoClass& rinfo, UnsignedInt& pointCount)
{
	if (pointCount > 0)
	{
		ShaderClass shader;
		switch (m_batchShaderType)
		{
			case ParticleSystemInfo::ADDITIVE:
				shader = ShaderClass::_PresetAdditiveSpriteShader;
				break;
			case ParticleSystemInfo::ALPHA:
				shader = ShaderClass::_PresetAlphaSpriteShader;
				break;
			case ParticleSystemInfo::ALPHA_TEST:
				shader = ShaderClass::_PresetATestSpriteShader;
				break;
			case ParticleSystemInfo::MULTIPLY:
				shader = ShaderClass::_PresetMultiplicativeSpriteShader;
				break;
		}

		if (m_batchParticleAlignment == ParticleSystemInfo::PARTICLE_ALIGNMENT_CONFORMING)
		{
			m_terrainParticles->setTexture(m_batchTexture.Peek());
			m_terrainParticles->setShader( shader );
			m_terrainParticles->setArrays( m_posBuffer, m_RGBABuffer, m_sizeBuffer, m_angleBuffer, pointCount );
			m_terrainParticles->setBoundingBox( m_currentBoundingBox );
			m_terrainParticles->render();
		}
		else // draw regular point group
		{
			m_pointGroup->Set_Texture(m_batchTexture.Peek());
			m_pointGroup->Set_Shader(shader);
			m_pointGroup->Set_Flag(PointGroupClass::TRANSFORM, true);
			m_pointGroup->Set_Point_Mode(PointGroupClass::QUADS);
			m_pointGroup->Set_Arrays(m_posBuffer, m_RGBABuffer, nullptr, m_sizeBuffer, m_angleBuffer,
				m_batchFlipbookGridLog2 != 0 ? m_frameBuffer : nullptr, pointCount);
			m_pointGroup->Set_Frame_Row_Column_Count_Log2(static_cast<unsigned char>(m_batchFlipbookGridLog2));
			m_pointGroup->Set_Frame_Mirror(true);
			m_pointGroup->Set_Billboard(m_batchParticleAlignment == ParticleSystemInfo::PARTICLE_ALIGNMENT_BILLBOARD);
			m_pointGroup->Set_Point_Frame(0);
			m_pointGroup->Render(rinfo);
		}

		pointCount = 0;
	}

	m_batchTexture.Clear();
	m_batchParticleAlignment = ParticleSystemInfo::PARTICLE_ALIGNMENT_BILLBOARD;
	m_batchShaderType = ParticleSystemInfo::INVALID_SHADER;
	m_batchFlipbookGridLog2 = 0;
}
