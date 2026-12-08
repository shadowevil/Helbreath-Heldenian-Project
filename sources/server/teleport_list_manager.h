#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

class CGame;
class CClient;

namespace hb::server::db
{
	class content_source;
}

namespace hb::server
{
	// Who an entry is for (the side column of teleport_destinations). aresden, elvine and both follow 2.20; all and
	// heldenian are the 3.82 additions (3.82 Game.cpp RequestTeleportListHandler, bDecodeTeleportList).
	namespace teleport_side
	{
		enum type : uint8_t
		{
			aresden,
			elvine,
			both,
			all,
			heldenian,
		};
	}

	// One row of teleport_destinations.
	struct teleport_destination
	{
		int teleport_id = 0;
		std::string npc_name;
		std::string source_location;
		std::string dest_map;
		int dest_x = -1;
		int dest_y = -1;
		int cost = 0;
		int min_level = 0;
		int max_level = 0;
		teleport_side::type side = teleport_side::both;
		bool hunter_allowed = false;
		bool neutral_allowed = false;
		bool criminal_allowed = false;
	};

	// The city hall teleport list (HH-0280): the 2.20 RequestTeleportListHandler and RequestChargedTeleportHandler
	// over the world table teleport_destinations.
	class teleport_list_manager
	{
	public:
		explicit teleport_list_manager(CGame& game) : m_game(game) {}

		/// <summary>Reads teleport_destinations, replacing what was loaded; false when the table cannot be read.</summary>
		/// <remarks>An empty table loads; the menu then lists nothing.</remarks>
		bool load(hb::server::db::content_source& db);

		[[nodiscard]] std::size_t size() const { return m_destinations.size(); }

		/// <summary>Answers RequestTeleportList (0x0EA03202) with ResponseTeleportList: the entries this player may buy here.</summary>
		/// <tags>city hall</tags>
		void request_teleport_list_handler(int client_h, const char* data, std::size_t size);

		/// <summary>Handles RequestChargedTeleport (0x0EA03204): checks the entry again, takes the gold and teleports.</summary>
		/// <tags>city hall, gold</tags>
		void request_charged_teleport_handler(int client_h, const char* data, std::size_t size);

	private:
		/// <summary>Returns why the charged teleport refuses this player (the client's RESPONSE_CHARGED_TELEPORT1..7), 0 when the entry is theirs.</summary>
		/// <tags>city hall</tags>
		/// <remarks>The list shows exactly the entries this returns 0 for.</remarks>
		[[nodiscard]] int16_t refusal(const teleport_destination& entry, const CClient& client) const;
		[[nodiscard]] bool is_on_source(const teleport_destination& entry, const CClient& client) const;
		[[nodiscard]] bool is_teleporter_on_map(int client_h, std::string_view npc_name, std::string_view request);
		[[nodiscard]] int dest_map_index(const teleport_destination& entry) const;
		[[nodiscard]] const teleport_destination* find(int teleport_id) const;
		[[nodiscard]] bool is_map_locked(const CClient& client) const;
		void send(int client_h, char* data, std::size_t size);

		CGame& m_game;
		std::vector<teleport_destination> m_destinations;
	};

} // namespace hb::server
