#pragma once

// The buffer sizes, name lengths, view parameters and game limits client and server must agree on.

namespace hb::shared::limits
{
	constexpr int MsgBufferSize        = 60000;

	/// <summary>The size of one config page: the server fills each config packet but the last to it, and the client derives how many entries came from it.</summary>
	/// <tags>config, page size, npc config, map config, color palette, attribute types</tags>
	constexpr int ConfigPageSize       = 7000;

	constexpr int ItemNameLen          = 42;
	constexpr int CharNameLen          = 11;   // 10 chars + null (wire size is 10)
	constexpr int NpcNameLen           = 21;   // 20 chars + null (wire size is 20)
	constexpr int AccountNameLen       = 11;   // 10 chars + null (wire size is 10)
	constexpr int AccountPassLen       = 11;   // 10 chars + null (wire size is 10)
	constexpr int AccountEmailLen      = 51;   // 50 chars + null
	constexpr int MapNameLen           = 11;   // 10 chars + null
	constexpr int MapDisplayNameLen    = 31;   // 30 chars + null
	constexpr int MaxMagicType         = 100;
	constexpr int MaxSkillType         = 60;
	constexpr int MaxNpcConfigs        = 200;
	constexpr int PlayerMaxLevel       = 180;
	constexpr int MaxItems             = 50;
	constexpr int MaxBankItems         = 2000;
	constexpr int DefaultBankItems     = 120;   // default of gameplay.max_bank_items: 2.20's DEF_MAXBANKITEMS (d-097)
	constexpr int MaxBuildItems        = 300;
	constexpr int MaxPartyMembers      = 8;     // the leader included, as in 2.20 (d-101)
	constexpr int MaxCharactersPerAccount = 4;
	constexpr int MaxCrusadeStructures = 300;

	/// <summary>The range an item's draw position in the inventory dialog may take (x 0..170, y -10..95).</summary>
	/// <tags>inventory, item position, clamp</tags>
	/// <remarks>The client clamps a drop to it, the server refuses a set-item-pos outside it and clamps stored positions to it on load.</remarks>
	constexpr int InventoryPosMinX     = 0;
	constexpr int InventoryPosMaxX     = 170;
	constexpr int InventoryPosMinY     = -10;
	constexpr int InventoryPosMaxY     = 95;
} // namespace hb::shared::limits

/// <summary>The view area: the tiles visible to the client.</summary>
/// <tags>view, tiles, view range</tags>
/// <remarks>Sized for 800x600 so both resolutions work: 800 / 32 = 25 tiles wide, (600 - 53) / 32 = 17 high.</remarks>
namespace hb::shared::view
{
	constexpr int TilesX             = 25;
	constexpr int TilesY             = 17;
	constexpr int RangeX             = TilesX / 2;                    // 12
	constexpr int RangeY             = TilesY / 2;                    // 8
	constexpr int InitDataTilesX     = TilesX;                        // 25
	constexpr int InitDataTilesY     = TilesY + 2;                    // 19
	constexpr int CenterX            = RangeX;                        // 12
	constexpr int CenterY            = RangeY + 1;                    // 9
	constexpr int MapDataBufferX     = 7;
	constexpr int MapDataBufferY     = 8;
	constexpr int PlayerPivotOffsetX = MapDataBufferX + CenterX;      // 19
	constexpr int PlayerPivotOffsetY = MapDataBufferY + CenterY;      // 17
	constexpr int MoveLocMaxEntries  = InitDataTilesX + InitDataTilesY; // 44
	constexpr int RangeBuffer        = 3;
} // namespace hb::shared::view

/// <summary>The byte offsets of the msg_id and msg_type in a message buffer.</summary>
/// <tags>protocol, message buffer</tags>
namespace hb::shared::net
{
	constexpr int MessageOffsetId   = 0;
	constexpr int MessageOffsetType = 4;
} // namespace hb::shared::net
