#include "world_content.h"

#include "log.h"

#include <utility>

namespace hb::server::db
{
	namespace
	{
		// Set and cleared by the main thread around database_set's lifetime; every loader runs in between.
		struct world_handover
		{
			schemata::driver::Connection* connection = nullptr;
			std::string file;
		};

		world_handover& handover()
		{
			static world_handover state;
			return state;
		}
	}

	void set_world_content(schemata::driver::Connection* connection, std::string path)
	{
		handover().connection = connection;
		handover().file = std::move(path);
	}

	const std::string& world_content_file()
	{
		return handover().file;
	}

	content_source open_world_content()
	{
		if (handover().connection == nullptr)
		{
			hb::logger::error("database: world content requested but world.db did not open and pass its ensure at boot");
			return {};
		}
		return content_source::borrow(*handover().connection);
	}

} // namespace hb::server::db
