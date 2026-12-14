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

// Notch / isla (schnusky-notch): el dock lleva el estado y anima la forma con resortes, porque un
// shader de obs-shaderfilter no guarda nada entre cuadros. Cada cuadro escribe ancho, alto, radios,
// margen y opacidad en los uniforms de notch.shader.

#pragma once

#include <obs.hpp>

#include <array>

namespace notch {

enum State { Hidden, Rest, Activity, Hud, Alert, Open, Search, COUNT };

// Nombres fijos: los usan las fuentes de contenido ("Notch: Reposo"…) y los atajos (notch_reposo…)
extern const std::array<const char *, COUNT> NAMES;   // Oculto, Reposo, Actividad, HUD, Aviso, Abierto, Buscar
extern const std::array<const char *, COUNT> HOTKEYS; // notch_oculto…
extern const std::array<const char *, COUNT> LOCALE;  // NotchHidden…
constexpr const char *CONTENT_PREFIX = "Notch: ";

// Ajustes del dock que se guardan en el propio filtro (no son uniforms del shader)
struct Config {
	int style = 0;      // 0 notch pegado arriba, 1 isla, 2 isla con medidas de iPhone
	double scale = 1.5; // píxeles por punto
	double bar = 30.0;  // alto de la barra en puntos
	double hudSecs = 1.5;
	double alertSecs = 4.0;
	bool reduceMotion = false;
	// false: los resortes avanzan con el QTimer del dock (~60 pasos/s, como siempre); true: un paso por
	// cuadro de OBS con los segundos de ese cuadro, así cada cuadro dibujado tiene su propio paso
	bool obsClock = false;
	static Config read(obs_source_t *filter);
	void write(obs_source_t *filter) const;
};

// Resorte subamortiguado, crítico o sobreamortiguado, resuelto en forma cerrada: el resultado no
// depende del tamaño del paso, así que un cuadro lento no lo vuelve inestable. Cambiar el destino a
// medio camino sigue desde la posición y la velocidad que lleva.
struct Spring {
	double x = 0.0, v = 0.0, target = 0.0;
	// response: periodo sin amortiguar (s); damping: 1 = sin rebote, > 1 más lento sin rebote.
	// true mientras se mueve.
	bool advance(double dt, double response, double damping, double eps);
	void snap() { x = target, v = 0.0; }
};

class Driver {
public:
	State state() const { return current; }
	bool active() const { return moving || until > 0.0 || contentAt >= 0.0; }

	// Primera vez: se coloca en Reposo sin animar
	void init(obs_source_t *filter, obs_source_t *parent, const Config &cfg);
	void go(State s, double now);
	void toggleOpen(double now);
	void setConfig(const Config &cfg);
	const Config &config() const { return cfg; }
	// Un paso de animación; escribe el filtro si algo cambió
	void tick(obs_source_t *filter, obs_source_t *parent, double now, double dt);

private:
	enum Motion { Small, Opening, Closing };
	Config cfg;
	State current = Rest, base = Rest;
	Motion motion = Small;
	double until = 0.0;      // fin de un estado temporal (HUD, Aviso)
	double contentAt = -1.0; // cuándo se muestra el contenido del estado nuevo
	bool contentPending = false;
	bool moving = false, dirty = true;
	Spring w, h, rTop, rBottom, top, alpha;

	void retarget();
	void write(obs_source_t *filter) const;
	void showContent(obs_source_t *parent, int which) const; // -1: ninguno
};

} // namespace notch
