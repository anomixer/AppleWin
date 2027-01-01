/*
  VERAYM.cpp - A2VERA FM audio (YM2151 / OPM2151) core wrapper around ymfm
*/
#include "StdAfx.h"

#include "VERAYM.h"

#include <cmath>

#include "Common.h"
#include "Core.h"
#include "CPU.h"

VERAYM::VERAYM()
	: m_chip(*this)
	, m_regSelect(0)
	, m_busyEndCycles(0)
	, m_resamplePhase(0)
	, m_prevL(0), m_prevR(0)
	, m_curL(0), m_curR(0)
{
	m_chip.reset();
}

VERAYM::~VERAYM()
{
}

void VERAYM::Reset()
{
	m_chip.reset();
	m_regSelect = 0;
	m_busyEndCycles = 0;
	m_resamplePhase = 0;
	m_prevL = m_prevR = m_curL = m_curR = 0;
}

void VERAYM::WriteRegSelect(uint8_t value)
{
	m_regSelect = value;
	m_chip.write(0, value); // address port
}

void VERAYM::WriteData(uint8_t value)
{
	m_chip.write(1, value); // data port — latches the selected register
	// ZSM retriggers a channel with a key-off write immediately followed by
	// a key-on write. The IRQ applies a whole tick's writes with no audio
	// render in between, so ymfm would sample the key state as permanently
	// "on" and only ever start the envelope once. Clocking one native sample
	// after a full key-off lets the release latch, so the next key-on starts
	// a fresh attack (this is what real hardware does with time passing).
	if (m_regSelect == 0x08 && (value & 0x78) == 0)
		ClockKeyOff();
}

uint8_t VERAYM::ReadData()
{
	return m_chip.read(1); // status port
}

void VERAYM::Generate(int16_t* outL, int16_t* outR)
{
	m_chip.generate(&m_output, 1);
	*outL = (int16_t)m_output.data[0];
	*outR = (int16_t)m_output.data[1];
}

void VERAYM::ClockKeyOff()
{
	m_prevL = m_curL;
	m_prevR = m_curR;
	Generate(&m_curL, &m_curR);
}

uint32_t VERAYM::GetSampleRate() const
{
	return m_chip.sample_rate(kYMClock);
}

void VERAYM::Render(int16_t* buf, int numSamples)
{
	const double ratio = static_cast<double>(GetSampleRate()) / 44100.0;
	for (int i = 0; i < numSamples; ++i)
	{
		m_resamplePhase += ratio;
		while (m_resamplePhase >= 1.0)
		{
			m_resamplePhase -= 1.0;
			m_prevL = m_curL;
			m_prevR = m_curR;
			Generate(&m_curL, &m_curR);
		}
		const double f = m_resamplePhase;
		buf[2 * i]     = static_cast<int16_t>(m_prevL + (m_curL - m_prevL) * f);
		buf[2 * i + 1] = static_cast<int16_t>(m_prevR + (m_curR - m_prevR) * f);
	}
}

void VERAYM::ymfm_set_busy_end(uint32_t clocks)
{
	// ymfm reports the BUSY window in YM2151 clocks (3.579545 MHz), not in
	// generated audio samples. Convert it to 6502 cycles so the guest sees
	// BUSY clear at the correct time instead of waiting for the next audio
	// update batch (~1 ms, many frame-budget cycles on a 1 MHz Apple II).
	const double cpuCycles = static_cast<double>(clocks) * g_fCurrentCLK6502 / kYMClock;
	m_busyEndCycles = g_nCumulativeCycles + static_cast<uint64_t>(std::ceil(cpuCycles));
}

bool VERAYM::ymfm_is_busy()
{
	return g_nCumulativeCycles < m_busyEndCycles;
}
