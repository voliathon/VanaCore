#pragma once

#include <string>

// Stone Relief's own textures ([graphics] relief=1). They don't ship with VanaCore: VanaStore's Downloads page fetches
// them from R2 into textures\stone-relief\*.zip (/store downloads, which /vana opens when Stone Relief is turned on
// without them: addons\vanacore\vana\relief.lua). Unpacked into cache\stone-relief at a start with relief on, and again whenever the zips change; then that
// folder is a texture pack ahead of any in [graphics] textures, so its remade paving is the one drawn.
namespace vanacore::relief_pack {

// The folder to add as a texture pack, its zips unpacked into it first when they changed. Empty when VanaCore has no
// zips, or they couldn't be unpacked (logged).
std::wstring folder(const std::wstring& vanacore_dir);

} // namespace vanacore::relief_pack
