// sprite_collection.h: RAII container for ISprite instances
//
// Provides array-like access with automatic memory management.

#pragma once

#include "sprite.h"
#include "sprite_factory.h"
#include "null_sprite.h"
#include <unordered_map>
#include <memory>
#include <functional>

namespace hb::shared::sprite {

class SpriteCollection;

//------------------------------------------------------------------
// SpriteProxy - Provides operator-> access and assignment
//------------------------------------------------------------------

class SpriteProxy {
public:
    SpriteProxy(SpriteCollection& collection, size_t index);

    ISprite* operator->();
    const ISprite* operator->() const;

    ISprite& operator*();
    const ISprite& operator*() const;

    SpriteProxy& operator=(ISprite* sprite);

    explicit operator bool() const;

    // Comparison operators for null checks (defined after SpriteCollection)
    bool operator==(std::nullptr_t) const;
    bool operator!=(std::nullptr_t) const;
    bool operator==(int zero) const;
    bool operator!=(int zero) const;

    ISprite* get();
    const ISprite* get() const;

private:
    SpriteCollection& m_collection;
    size_t m_index;
};

//------------------------------------------------------------------
// SpriteCollection - RAII container for sprites
//------------------------------------------------------------------

class SpriteCollection {
public:
    struct SpriteDeleter {
        void operator()(ISprite* sprite) const {
            if (sprite) {
                Sprites::destroy(sprite);
            }
        }
    };

    using SpritePtr = std::unique_ptr<ISprite, SpriteDeleter>;

    SpriteCollection() = default;
    ~SpriteCollection() = default;

    SpriteCollection(const SpriteCollection&) = delete;
    SpriteCollection& operator=(const SpriteCollection&) = delete;

    SpriteCollection(SpriteCollection&&) = default;
    SpriteCollection& operator=(SpriteCollection&&) = default;

    //------------------------------------------------------------------
    // Array-style Access
    //------------------------------------------------------------------

    // Returns a proxy for array-style access: collection[index]->draw(...)
    SpriteProxy operator[](size_t index);

    /// <summary>Const access returns raw pointer (no proxy assignment).</summary>
    const ISprite* operator[](size_t index) const;

    //------------------------------------------------------------------
    // Direct Access
    //------------------------------------------------------------------

    ISprite* get(size_t index);
    const ISprite* get(size_t index) const;

    void set(size_t index, ISprite* sprite);

    /// <summary>Takes the sprite (sprite_builder's result); a null one removes the slot, as set does.</summary>
    void set(size_t index, SpritePtr sprite);

    ISprite* create(size_t index, const std::string& asset_name, int spriteIndex, bool alphaEffect = true);

    void remove(size_t index);

    void clear();

    //------------------------------------------------------------------
    // Query
    //------------------------------------------------------------------

    size_t size() const { return m_sprites.size(); }

    bool contains(size_t index) const;

    bool empty() const { return m_sprites.empty(); }

    void swap_indices(size_t index_a, size_t index_b);

    //------------------------------------------------------------------
    // Iteration
    //------------------------------------------------------------------

    auto begin() { return m_sprites.begin(); }
    auto end() { return m_sprites.end(); }
    auto begin() const { return m_sprites.begin(); }
    auto end() const { return m_sprites.end(); }
    auto cbegin() const { return m_sprites.cbegin(); }
    auto cend() const { return m_sprites.cend(); }

    //------------------------------------------------------------------
    // Bulk Operations
    //------------------------------------------------------------------

    void preloadAll();

    void unloadAll();

    void restoreAll();

private:
    std::unordered_map<size_t, SpritePtr> m_sprites;
};

//------------------------------------------------------------------
// SpriteProxy Implementation
//------------------------------------------------------------------

inline SpriteProxy::SpriteProxy(SpriteCollection& collection, size_t index)
    : m_collection(collection)
    , m_index(index)
{
}

inline ISprite* SpriteProxy::operator->()
{
    ISprite* sprite = m_collection.get(m_index);
    return sprite ? sprite : GetNullSprite();
}

inline const ISprite* SpriteProxy::operator->() const
{
    const ISprite* sprite = m_collection.get(m_index);
    return sprite ? sprite : GetNullSprite();
}

inline ISprite& SpriteProxy::operator*()
{
    ISprite* sprite = m_collection.get(m_index);
    return sprite ? *sprite : NullSprite::Instance();
}

inline const ISprite& SpriteProxy::operator*() const
{
    const ISprite* sprite = m_collection.get(m_index);
    return sprite ? *sprite : NullSprite::Instance();
}

inline SpriteProxy& SpriteProxy::operator=(ISprite* sprite)
{
    m_collection.set(m_index, sprite);
    return *this;
}

inline SpriteProxy::operator bool() const
{
    return m_collection.get(m_index) != nullptr;
}

inline bool SpriteProxy::operator==(std::nullptr_t) const
{
    return m_collection.get(m_index) == nullptr;
}

inline bool SpriteProxy::operator!=(std::nullptr_t) const
{
    return m_collection.get(m_index) != nullptr;
}

inline bool SpriteProxy::operator==(int zero) const
{
    return zero == 0 && m_collection.get(m_index) == nullptr;
}

inline bool SpriteProxy::operator!=(int zero) const
{
    return zero == 0 && m_collection.get(m_index) != nullptr;
}

inline ISprite* SpriteProxy::get()
{
    return m_collection.get(m_index);
}

inline const ISprite* SpriteProxy::get() const
{
    return m_collection.get(m_index);
}

//------------------------------------------------------------------
// SpriteCollection Implementation
//------------------------------------------------------------------

inline SpriteProxy SpriteCollection::operator[](size_t index)
{
    return SpriteProxy(*this, index);
}

inline const ISprite* SpriteCollection::operator[](size_t index) const
{
    return get(index);
}

inline ISprite* SpriteCollection::get(size_t index)
{
    auto it = m_sprites.find(index);
    return (it != m_sprites.end()) ? it->second.get() : nullptr;
}

inline const ISprite* SpriteCollection::get(size_t index) const
{
    auto it = m_sprites.find(index);
    return (it != m_sprites.end()) ? it->second.get() : nullptr;
}

inline void SpriteCollection::set(size_t index, ISprite* sprite)
{
    if (sprite) {
        m_sprites[index] = SpritePtr(sprite);
    }
    else {
        m_sprites.erase(index);
    }
}

inline void SpriteCollection::set(size_t index, SpritePtr sprite)
{
    set(index, sprite.release());
}

inline ISprite* SpriteCollection::create(size_t index, const std::string& asset_name, int spriteIndex, bool alphaEffect)
{
    ISprite* sprite = Sprites::create(asset_name, spriteIndex, alphaEffect);
    if (sprite) {
        m_sprites[index] = SpritePtr(sprite);
    }
    return sprite;
}

inline void SpriteCollection::remove(size_t index)
{
    m_sprites.erase(index);
}

inline void SpriteCollection::clear()
{
    m_sprites.clear();
}

inline bool SpriteCollection::contains(size_t index) const
{
    return m_sprites.find(index) != m_sprites.end();
}

inline void SpriteCollection::preloadAll()
{
    for (auto& pair : m_sprites) {
        if (pair.second) {
            pair.second->Preload();
        }
    }
}

inline void SpriteCollection::unloadAll()
{
    for (auto& pair : m_sprites) {
        if (pair.second) {
            pair.second->Unload();
        }
    }
}

inline void SpriteCollection::restoreAll()
{
    for (auto& pair : m_sprites) {
        if (pair.second) {
            pair.second->Restore();
        }
    }
}

inline void SpriteCollection::swap_indices(size_t index_a, size_t index_b)
{
    auto it_a = m_sprites.find(index_a);
    auto it_b = m_sprites.find(index_b);
    bool has_a = it_a != m_sprites.end();
    bool has_b = it_b != m_sprites.end();

    if (has_a && has_b)
    {
        std::swap(it_a->second, it_b->second);
    }
    else if (has_a)
    {
        m_sprites[index_b] = std::move(it_a->second);
        m_sprites.erase(it_a);
    }
    else if (has_b)
    {
        m_sprites[index_a] = std::move(it_b->second);
        m_sprites.erase(it_b);
    }
}

} // namespace hb::shared::sprite
