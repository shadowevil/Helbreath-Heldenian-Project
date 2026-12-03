#pragma once

#include "common_types.h"


class CStrategicPoint
{
public:
	inline CStrategicPoint()
	{
		m_x	= 0;
		m_y	= 0;
		m_side = 0;
	}

	inline virtual ~CStrategicPoint()
	{
	}

	int		m_side;			// owning side; 0 = neutral
	int     m_value;
	int		m_x, m_y;
};
