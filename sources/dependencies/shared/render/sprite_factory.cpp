// sprite_factory.cpp: Static member implementations for Sprites class

#include "sprite_factory.h"

namespace hb::shared::sprite {

ISpriteFactory* Sprites::s_factory = nullptr;

void Sprites::set_factory(ISpriteFactory* factory) {
    s_factory = factory;
}

ISpriteFactory* Sprites::get_factory() {
    return s_factory;
}

void Sprites::destroy(ISprite* sprite) {
    if (s_factory && sprite) {
        s_factory->destroy_sprite(sprite);
    }
}

void Sprites::set_ambient_light_level(int level) {
    if (s_factory) {
        s_factory->set_ambient_light_level(level);
    }
}

int Sprites::get_ambient_light_level() {
    if (s_factory) {
        return s_factory->get_ambient_light_level();
    }
    return 1;
}

} // namespace hb::shared::sprite
