// build_item.h: one manufacture recipe, as read from contents/bitemcfg.txt (generated from builditem_configs)

#pragma once
#include <cstdint>
#include <string>

class build_item
{
public:
	bool m_build_enabled = false;
	std::string m_name;            // the wire key: the server looks the recipe up by this name
	short m_item_id = 0;           // the product (an item id, as CItem::m_id_num)
	int m_made_plus = 0;           // the +N the product is made with
	int m_skill_limit = 0;
	int m_max_skill = 0;
	// Ingredients, slots 1..6 (index 0 unused, as in the original); a slot with count 0 is empty
	short m_element_id[7] = {};
	uint32_t m_element_count[7] = {};
	bool m_element_flag[7] = {};
};
