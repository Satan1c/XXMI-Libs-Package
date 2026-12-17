#pragma once

#include <algorithm>
#include <cstdint>

class FPSCounter
{
public:
	explicit FPSCounter(const float smoothing = 0.1f, const float min_fps = 1.0f) : 
		m_smoothing(std::clamp(smoothing, 0.0f, 1.0f)),
		m_max_delta(static_cast<uint64_t>(1'000'000.0f / (std::max)(min_fps, 0.001f)))
	{}

	void Update(uint64_t system_tick_count);
	[[nodiscard]] float GetFPS() const;

private:
	float m_smoothing;
	uint64_t m_max_delta;

	uint64_t m_last_tick = 0;
	float m_average_frame_time = 0.0f;
	float m_fps = 0.0f;
	bool m_initialized = false;
};

inline void FPSCounter::Update(const uint64_t system_tick_count)
{
	if (!m_initialized)
	{
		m_last_tick = system_tick_count;
		m_initialized = true;
		return;
	}

	const uint64_t delta = system_tick_count - m_last_tick;
	m_last_tick = system_tick_count;

	// Ignore zero frame times and long pauses.
	if (delta == 0 || delta > m_max_delta)
		return;

	const float frame_time = delta / 1'000'000.0f;

	if (m_average_frame_time == 0.0f)
		m_average_frame_time = frame_time;
	else
		m_average_frame_time += (frame_time - m_average_frame_time) * m_smoothing;

	m_fps = 1.0f / m_average_frame_time;
}

inline float FPSCounter::GetFPS() const
{
	return m_fps;
}
