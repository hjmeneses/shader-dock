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

// Manifiesto de shaders propios (data/shaders.json, la fuente de verdad del catálogo):
// cómo reconocer cada filtro y qué controles darle.

#pragma once

#include <functional>
#include <string>
#include <vector>

struct ManifestEntry {
	std::string repo;
	std::string label;
	std::string label_en;
	std::string type; // sequence, continuous, stinger, corners, notch
	double duration = 0.0;
	std::vector<std::string> files; // nombres de archivo .shader, en minúsculas
	std::vector<std::string> kinds; // tipos de filtro nativos (plugins)
	// Con kinds: solo filtros cuyo ajuste "pack" sea uno de estos (Schnusky FX usa un tipo para todos
	// sus packs). Una entrada sin packs es la de reserva para ese tipo.
	std::vector<std::string> packs;
	// Ajuste del filtro (true/false) que lo enciende y lo apaga con su propia animación, como la tele de
	// Schnusky FX. Es aparte del interruptor del dock, que quita el filtro de golpe.
	std::string power;

	const std::string &display_label() const;
};

class QObject;

namespace manifest {
void load();
// Baja la lista más reciente del repo en segundo plano; si cambió, la guarda en la carpeta de
// configuración, recarga y llama a changed (en el hilo de Qt). Sin red, se queda la que había.
void fetch(QObject *owner, std::function<void()> changed);
void shutdown(); // corta la descarga si sigue en curso (al descargar el plugin)
const ManifestEntry *by_file(const std::string &file_lower);
const ManifestEntry *by_kind(const std::string &kind, const std::string &pack = {});
} // namespace manifest
