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

// The decals that the logic of the server draws on the ground, like the mark at the target of a general's power
// (ENGINE_EVENT_RADIUS_DECAL of GameNetwork/NetAuthorityEngine.h): their starts, changes and ends come back as they
// went, and a broken event, or one with a size or an opacity the decal cannot use, is refused whole.

#include <gtest/gtest.h>

#include <limits>

#include "GameNetwork/NetAuthorityEngine.h"

namespace
{

/// The mark of a Carpet Bomb as SUPERWEAPON_CarpetBomb of ObjectCreationList.ini makes it.
ReplicatedRadiusDecal carpetBombMark()
{
	ReplicatedRadiusDecal decal;
	decal.decalID = 4711;
	decal.action = ReplicatedRadiusDecal::DECAL_START;
	decal.ownerIndex = 3;
	decal.onlyOwner = TRUE;
	decal.texture = "SCCA10Strike_USA";
	decal.shadowType = 0x20;      // SHADOW_ALPHA_DECAL
	decal.minOpacity = 0.25f;
	decal.maxOpacity = 0.5f;
	decal.throbFrames = 15;       // 500 ms
	decal.color = 0xFFFF9C00u;    // R:255 G:156 B:0 A:255
	decal.radius = 180.0f;
	decal.position.x = 1234.5f;
	decal.position.y = 2345.25f;
	decal.position.z = 17.0f;
	return decal;
}

ReplicatedRadiusDecal roundTrip(const ReplicatedRadiusDecal& decal)
{
	std::vector<uint8_t> event;
	WriteRadiusDecalEvent(decal, event);
	EXPECT_EQ(GetEventKind(event), ENGINE_EVENT_RADIUS_DECAL);
	ReplicatedRadiusDecal read;
	EXPECT_TRUE(ReadRadiusDecalEvent(event, read));
	return read;
}

} // namespace

TEST(RadiusDecalEvent, AStartComesBackWithItsTemplateOwnerAndPlace)
{
	const ReplicatedRadiusDecal decal = carpetBombMark();
	const ReplicatedRadiusDecal read = roundTrip(decal);
	EXPECT_EQ(read.decalID, decal.decalID);
	EXPECT_EQ(read.action, ReplicatedRadiusDecal::DECAL_START);
	EXPECT_EQ(read.ownerIndex, decal.ownerIndex);
	EXPECT_TRUE(read.onlyOwner);
	EXPECT_EQ(read.texture.compare(decal.texture), 0);
	EXPECT_EQ(read.shadowType, decal.shadowType);
	EXPECT_EQ(read.minOpacity, decal.minOpacity);
	EXPECT_EQ(read.maxOpacity, decal.maxOpacity);
	EXPECT_EQ(read.throbFrames, decal.throbFrames);
	EXPECT_EQ(read.color, decal.color);
	EXPECT_EQ(read.radius, decal.radius);
	EXPECT_NEAR(read.position.x, decal.position.x, 0.1f);
	EXPECT_NEAR(read.position.y, decal.position.y, 0.1f);
	EXPECT_NEAR(read.position.z, decal.position.z, 0.1f);
	EXPECT_FALSE(read.hasOpacity);
}

TEST(RadiusDecalEvent, ADecalForEverybodyAndOneWithTheOpacityOfTheLogicKeepThem)
{
	// Like a grid of a spy satellite's scan, which the logic fades itself, in the color of no owner.
	ReplicatedRadiusDecal decal = carpetBombMark();
	decal.onlyOwner = FALSE;
	decal.color = 0;
	decal.shadowType = 0x40;      // SHADOW_ADDITIVE_DECAL
	decal.hasOpacity = TRUE;
	decal.opacity = 0.375f;
	const ReplicatedRadiusDecal read = roundTrip(decal);
	EXPECT_FALSE(read.onlyOwner);
	EXPECT_EQ(read.color, 0u);
	EXPECT_EQ(read.shadowType, 0x40u);
	EXPECT_TRUE(read.hasOpacity);
	EXPECT_EQ(read.opacity, 0.375f);
}

TEST(RadiusDecalEvent, AChangeBringsThePlaceAndTheOpacityAndAnEndOnlyTheDecal)
{
	ReplicatedRadiusDecal moved;
	moved.decalID = 9;
	moved.action = ReplicatedRadiusDecal::DECAL_CHANGE;
	moved.position.x = -40.0f;
	moved.position.y = 5000.0f;
	ReplicatedRadiusDecal read = roundTrip(moved);
	EXPECT_EQ(read.action, ReplicatedRadiusDecal::DECAL_CHANGE);
	EXPECT_EQ(read.decalID, 9u);
	EXPECT_NEAR(read.position.x, -40.0f, 0.1f);
	EXPECT_NEAR(read.position.y, 5000.0f, 0.1f);
	EXPECT_FALSE(read.hasOpacity);

	moved.hasOpacity = TRUE;
	moved.opacity = 0.0f;
	read = roundTrip(moved);
	EXPECT_TRUE(read.hasOpacity);
	EXPECT_EQ(read.opacity, 0.0f);

	ReplicatedRadiusDecal gone;
	gone.decalID = 9;
	gone.action = ReplicatedRadiusDecal::DECAL_END;
	std::vector<uint8_t> event;
	WriteRadiusDecalEvent(gone, event);
	EXPECT_LE(event.size(), 3u);
	ASSERT_TRUE(ReadRadiusDecalEvent(event, read));
	EXPECT_EQ(read.action, ReplicatedRadiusDecal::DECAL_END);
	EXPECT_EQ(read.decalID, 9u);
}

TEST(RadiusDecalEvent, ABrokenEventIsRefusedAndLeavesTheDecalAsItWas)
{
	std::vector<uint8_t> event;
	WriteRadiusDecalEvent(carpetBombMark(), event);

	ReplicatedRadiusDecal kept;
	kept.decalID = 77;
	std::vector<uint8_t> cut(event.begin(), event.end() - 1);
	EXPECT_FALSE(ReadRadiusDecalEvent(cut, kept));
	std::vector<uint8_t> longer(event);
	longer.push_back(0);
	EXPECT_FALSE(ReadRadiusDecalEvent(longer, kept));
	std::vector<uint8_t> otherKind(event);
	otherKind[0] = ENGINE_EVENT_LOCKON;
	EXPECT_FALSE(ReadRadiusDecalEvent(otherKind, kept));
	EXPECT_EQ(kept.decalID, 77u);
}

TEST(RadiusDecalEvent, ASizeOrAnOpacityTheDecalCannotUseIsRefused)
{
	ReplicatedRadiusDecal decal = carpetBombMark();
	ReplicatedRadiusDecal read;
	std::vector<uint8_t> event;

	decal.radius = 0.0f;   // the shadow manager divides by the size
	WriteRadiusDecalEvent(decal, event);
	EXPECT_FALSE(ReadRadiusDecalEvent(event, read));

	decal = carpetBombMark();
	decal.radius = std::numeric_limits<float>::quiet_NaN();
	WriteRadiusDecalEvent(decal, event);
	EXPECT_FALSE(ReadRadiusDecalEvent(event, read));

	decal = carpetBombMark();
	decal.maxOpacity = std::numeric_limits<float>::infinity();
	WriteRadiusDecalEvent(decal, event);
	EXPECT_FALSE(ReadRadiusDecalEvent(event, read));

	decal = carpetBombMark();
	decal.texture.clear();
	WriteRadiusDecalEvent(decal, event);
	EXPECT_FALSE(ReadRadiusDecalEvent(event, read));

	decal = carpetBombMark();
	decal.decalID = 0;
	WriteRadiusDecalEvent(decal, event);
	EXPECT_FALSE(ReadRadiusDecalEvent(event, read));
}
