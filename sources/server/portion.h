#pragma once

class CPortion
{
public:
	inline CPortion()
	{
		m_skill_limit = 0;
		m_difficulty = 0;

		for(int i = 0; i < 12; i++)
			m_array[i] = -1;
	}

	inline virtual ~CPortion()
	{

	}

	int m_result_item_id = -1;
	short m_array[12];

	int   m_skill_limit, m_difficulty;

};
