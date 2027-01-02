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

// TheSuperHackers @feature tedovichka 04/11/2026 A percent that the server sends now and then, shown on the client
// as it goes on between its updates: the clock of a production, which comes a few times a second, and the height of
// a structure under construction, which comes in whole percent. The game advances both every frame.

#pragma once

#include <cstdint>

namespace NetAuthority
{

/// A percent from 0 to 100 that grows on the server, like the progress of a production or of a construction. Between
/// two values of the server the client shows it growing at the rate it grew between the last two, at most by the
/// step between them: a production that waits, for power or for money, stops one step ahead of the server at worst,
/// and goes on once the server passed that. Never more than 100. Frames are those of the client; it shows at any
/// time between them, as a drawing between two frames does. What it shows never goes back while the value of the server
/// grows: when a value comes that is behind what was shown, as one that the network brought late, the clock waits for
/// the server to reach it. A countdown that goes up for a moment is seen at once.
class ProgressSmoother
{
public:
	/// The value of the server, as the client has it on that frame. The same value again changes nothing: a value
	/// counts from the frame it came. A lower one, as of a new production, starts over.
	void set(float value, uint32_t frame)
	{
		if (!m_known || value < m_value)
		{
			m_known = true;
			m_value = value;
			m_frame = frame;
			m_rate = 0.0f;
			m_step = 0.0f;
			m_floor = value;
			return;
		}
		if (value == m_value)
			return;
		if (frame > m_frame)
		{
			m_step = value - m_value;
			m_rate = m_step / static_cast<float>(frame - m_frame);
		}
		m_value = value;
		m_frame = frame;
	}

	/// What to show at that time, in frames.
	float shown(double time)
	{
		float value = m_value;
		if (m_rate > 0.0f && time > static_cast<double>(m_frame))
		{
			const float ahead = m_rate * static_cast<float>(time - static_cast<double>(m_frame));
			value += ahead < m_step ? ahead : m_step;
			if (value > 100.0f)
				value = m_value < 100.0f ? 100.0f : m_value;
		}
		if (value > m_floor)
			m_floor = value;
		return m_floor;
	}

	/// The last value of the server.
	float value() const { return m_value; }

private:
	float m_value = 0.0f;
	uint32_t m_frame = 0;   ///< When the value came
	float m_rate = 0.0f;    ///< Its growth per frame between the last two values
	float m_step = 0.0f;    ///< How much it grew between them
	float m_floor = 0.0f;   ///< The most it showed: never less from then on
	bool m_known = false;
};

} // namespace NetAuthority
