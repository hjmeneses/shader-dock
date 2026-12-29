/*
Shader Dock
Copyright (C) 2026 hjmeneses

This program is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation; either version 2 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License along
with this program. If not, see <https://www.gnu.org/licenses/>
*/

// Órdenes para otros programas por obs-websocket (CallVendorRequest, vendorName "shader-dock").
// Sin obs-websocket, el dock funciona igual y estas órdenes no existen.

#pragma once

class ShaderDock;

namespace websocket {
// Solo desde obs_module_post_load: antes, obs-websocket puede no haber cargado
void start(ShaderDock *dock);
} // namespace websocket
