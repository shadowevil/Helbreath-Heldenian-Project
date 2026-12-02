#pragma once

class CGame;

/// <summary>The dialog sprites of the user interface pack (HH-0609): the old multi-frame interface sheets rebuilt from one
/// picture per frame, so every draw call keeps its slot and frame number.</summary>
/// <tags>user interface, dialog sprites, asset archive, sprite loading</tags>
/// <remarks>
/// Slots and their frames (the old frame number -> user_interface/&lt;name&gt;.png, frames without a name draw nothing):
/// InterfaceNdCrusade (72) the crusade dialogs' 44 frames -> crusade/*; InterfaceNdInventory (67) frame 0 inventory/bag,
/// 1 inventory/upgrade_hover, 2 inventory/manufacture_hover, 10 crafting/pot; InterfaceMagicNumerals (22) frame 19
/// magic/circles, 20-29 magic/circle_01..10 (frames 0-18 and 30-39 were never drawn); InterfaceSlateTablet (23) the six
/// frames of slates/tablet.png. A picture's user_interface.json entry may give a "scale" (image pixels per logical pixel)
/// or a "logical_rect" (where a high-resolution picture sits inside the old frame, any scale).
/// </remarks>
namespace hb::client
{

/// <summary>Fills the interface dialog slots of game.m_sprite from the archives. Game thread, after the sprite factory and
/// the asset library are set up; a missing picture is warned and draws nothing.</summary>
void load_interface_sprites(CGame& game);

}
