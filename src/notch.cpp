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

#include "notch.hpp"

#include <algorithm>
#include <cmath>
#include <string>

namespace notch {

const std::array<const char *, COUNT> NAMES = {"Oculto", "Reposo", "Actividad", "HUD", "Aviso", "Abierto", "Buscar"};
const std::array<const char *, COUNT> HOTKEYS = {"notch_oculto", "notch_reposo",  "notch_actividad", "notch_hud",
						 "notch_aviso",  "notch_abierto", "notch_buscar"};
const std::array<const char *, COUNT> LOCALE = {"NotchHidden", "NotchRest", "NotchActivity", "NotchHud",
						"NotchAlert",  "NotchOpen", "NotchSearch"};

namespace {

constexpr double PI = 3.14159265358979323846;

// Claves propias del dock dentro de los ajustes del filtro
const char *K_STYLE = "sd_notch_style";
const char *K_SCALE = "sd_notch_scale";
const char *K_BAR = "sd_notch_bar";
const char *K_HUD = "sd_notch_hud_secs";
const char *K_ALERT = "sd_notch_alert_secs";
const char *K_REDUCE = "sd_notch_reduce_motion";
const char *K_OBS_CLOCK = "sd_notch_obs_clock";

bool big(State s)
{
	return s == Alert || s == Open || s == Search;
}

bool temporary(State s)
{
	return s == Hud || s == Alert;
}

// Medidas en puntos: ancho, alto, radio de arriba (orejas del notch), radio de abajo, margen superior
struct Shape {
	double w, h, rTop, rBottom, top;
};

Shape shape_of(State s, const Config &c)
{
	const double bar = c.bar;
	if (c.style == 0) {
		switch (s) {
		case Hidden:
			return {129, bar * 0.5, 4, 6, 0};
		case Rest:
			return {184, bar, 6, 9, 0};
		case Activity:
			return {208, bar, 6, 9, 0};
		case Hud:
			return {220, bar, 6, 9, 0};
		case Alert:
			return {344, bar + 50, 12, 20, 0};
		case Search:
			return {460, bar + 44, 14, 22, 0};
		default:
			return {338, bar + 106, 19, 24, 0};
		}
	}
	if (c.style == 2) {
		// iPhone: la isla en reposo mide 126 x 37 pt a 11 pt del borde; las expandidas llegan a
		// 370 pt de ancho, como la búsqueda de iOS 26. Aquí la barra no cuenta: no hay barra de menús.
		switch (s) {
		case Hidden:
			return {100, 30, 0, 15, 14.5};
		case Rest:
			return {126, 37, 0, 18.5, 11};
		case Activity:
			return {154, 37, 0, 18.5, 11};
		case Hud:
			return {200, 37, 0, 18.5, 11};
		case Alert:
			return {370, 84, 0, 36, 11};
		case Search:
			return {370, 89, 0, 44.5, 11};
		default:
			return {370, 168, 0, 44, 11};
		}
	}
	const double top = std::max((bar - 22.0) / 2.0, 0.0);
	switch (s) {
	case Hidden:
		return {90, 14, 0, 7, top + 4};
	case Rest:
		return {112, 22, 0, 11, top};
	case Activity:
		return {150, 22, 0, 11, top};
	case Hud:
		return {176, 22, 0, 11, top};
	case Alert:
		return {320, 54, 0, 20, top};
	case Search:
		return {420, 44, 0, 22, top};
	default:
		return {300, 134, 0, 24, top};
	}
}

} // namespace

/* ------------------------------------------------------------------ ajustes */

Config Config::read(obs_source_t *filter)
{
	Config c;
	OBSDataAutoRelease s = obs_source_get_settings(filter);
	if (obs_data_has_user_value(s, K_STYLE))
		c.style = (int)obs_data_get_int(s, K_STYLE);
	if (obs_data_has_user_value(s, K_SCALE))
		c.scale = obs_data_get_double(s, K_SCALE);
	if (obs_data_has_user_value(s, K_BAR))
		c.bar = obs_data_get_double(s, K_BAR);
	if (obs_data_has_user_value(s, K_HUD))
		c.hudSecs = obs_data_get_double(s, K_HUD);
	if (obs_data_has_user_value(s, K_ALERT))
		c.alertSecs = obs_data_get_double(s, K_ALERT);
	c.reduceMotion = obs_data_get_bool(s, K_REDUCE);
	c.obsClock = obs_data_get_bool(s, K_OBS_CLOCK);
	c.style = std::clamp(c.style, 0, 2);
	c.scale = std::clamp(c.scale, 0.5, 4.0);
	c.bar = std::clamp(c.bar, 16.0, 60.0);
	return c;
}

void Config::write(obs_source_t *filter) const
{
	OBSDataAutoRelease d = obs_data_create();
	obs_data_set_int(d, K_STYLE, style);
	obs_data_set_double(d, K_SCALE, scale);
	obs_data_set_double(d, K_BAR, bar);
	obs_data_set_double(d, K_HUD, hudSecs);
	obs_data_set_double(d, K_ALERT, alertSecs);
	obs_data_set_bool(d, K_REDUCE, reduceMotion);
	obs_data_set_bool(d, K_OBS_CLOCK, obsClock);
	obs_source_update(filter, d);
}

/* ------------------------------------------------------------------ resorte */

bool Spring::advance(double dt, double response, double damping, double eps)
{
	const double w0 = 2.0 * PI / response;
	const double y0 = x - target; // desplazamiento respecto al destino
	const double v0 = v;
	double y, vy;
	if (damping > 1.0 + 1e-6) {
		// Sobreamortiguado: dos exponenciales con raíces r1, r2 = -w0·(ζ ∓ sqrt(ζ² - 1))
		const double s = w0 * std::sqrt(damping * damping - 1.0);
		const double r1 = -damping * w0 + s, r2 = -damping * w0 - s;
		const double c2 = (v0 - r1 * y0) / (r2 - r1);
		const double c1 = y0 - c2;
		const double e1 = std::exp(r1 * dt), e2 = std::exp(r2 * dt);
		y = c1 * e1 + c2 * e2;
		vy = c1 * r1 * e1 + c2 * r2 * e2;
	} else if (damping >= 1.0) {
		// Crítico: y(t) = (y0 + (v0 + w0·y0)·t)·e^(-w0·t)
		const double c = v0 + w0 * y0;
		const double e = std::exp(-w0 * dt);
		y = (y0 + c * dt) * e;
		vy = (v0 - w0 * c * dt) * e;
	} else {
		// Subamortiguado: oscila con wd y la envolvente cae con damping·w0
		const double decay = damping * w0;
		const double wd = w0 * std::sqrt(1.0 - damping * damping);
		const double e = std::exp(-decay * dt);
		const double cs = std::cos(wd * dt), sn = std::sin(wd * dt);
		y = e * (y0 * cs + (v0 + decay * y0) / wd * sn);
		vy = e * (v0 * cs - (decay * v0 + w0 * w0 * y0) / wd * sn);
	}
	x = target + y;
	v = vy;
	if (std::fabs(y) < eps && std::fabs(vy) < eps * 8.0) {
		snap();
		return false;
	}
	return true;
}

/* ------------------------------------------------------------------ estados */

void Driver::init(obs_source_t *filter, obs_source_t *parent, const Config &c)
{
	cfg = c;
	current = base = Rest;
	retarget();
	for (Spring *s : {&w, &h, &rTop, &rBottom, &top, &alpha})
		s->snap();
	write(filter);
	showContent(parent, Rest);
	dirty = false;
	moving = false;
}

void Driver::retarget()
{
	const Shape s = shape_of(current, cfg);
	const double k = cfg.scale;
	w.target = s.w * k;
	h.target = s.h * k;
	rTop.target = s.rTop * k;
	rBottom.target = s.rBottom * k;
	top.target = s.top * k;
	alpha.target = current == Hidden ? 0.0 : 1.0;
	moving = true;
}

void Driver::go(State s, double now)
{
	if (s == current && !temporary(s))
		return;
	const bool wasBig = big(current);
	motion = big(s) ? Opening : wasBig ? Closing : Small;
	if (temporary(s)) {
		until = now + (s == Hud ? cfg.hudSecs : cfg.alertSecs);
	} else {
		base = s;
		until = 0.0;
	}
	current = s;
	// El contenido viejo se va al instante; el nuevo entra cuando la forma ya tiene espacio
	contentPending = true;
	contentAt = now + (big(s) ? 0.0 : wasBig ? 0.12 : 0.07);
	dirty = true;
	retarget();
}

void Driver::toggleOpen(double now)
{
	if (current == Open)
		go(base != Open ? base : Rest, now);
	else
		go(Open, now);
}

void Driver::setConfig(const Config &c)
{
	cfg = c;
	dirty = true;
	retarget(); // cambiar estilo o escala también se anima
}

void Driver::tick(obs_source_t *filter, obs_source_t *parent, double now, double dt)
{
	if (until > 0.0 && now >= until) {
		until = 0.0;
		go(base == current ? Rest : base, now);
	}
	if (contentPending) {
		showContent(parent, -1);
		contentPending = false;
	}
	if (contentAt >= 0.0 && now >= contentAt) {
		showContent(parent, current);
		contentAt = -1.0;
	}

	double response, damping;
	switch (motion) {
	case Opening:
		response = 0.50, damping = 0.64;
		break;
	case Closing:
		response = 0.42, damping = 0.86;
		break;
	default:
		response = 0.36, damping = 0.72;
		break;
	}
	if (cfg.reduceMotion)
		response = 0.20, damping = 1.0;

	dt = std::clamp(dt, 0.0, 0.1);
	bool any = false;
	for (Spring *s : {&w, &h, &rTop, &rBottom, &top})
		any |= s->advance(dt, response, damping, 0.05);
	any |= alpha.advance(dt, 0.25, 1.0, 0.004);
	if (any || dirty || moving)
		write(filter);
	moving = any;
	dirty = false;
}

void Driver::write(obs_source_t *filter) const
{
	OBSDataAutoRelease d = obs_data_create();
	obs_data_set_int(d, "notch_style", cfg.style);
	obs_data_set_double(d, "notch_w", std::max(w.x, 0.0));
	obs_data_set_double(d, "notch_h", std::max(h.x, 0.0));
	obs_data_set_double(d, "radius_top", std::max(rTop.x, 0.0));
	obs_data_set_double(d, "radius_bottom", std::max(rBottom.x, 0.0));
	obs_data_set_double(d, "notch_top", std::max(top.x, 0.0));
	obs_data_set_double(d, "notch_alpha", std::clamp(alpha.x, 0.0, 1.0));
	// La cámara solo existe en la isla de iPhone: mide lo que la isla en reposo y no se anima
	const Shape cam = shape_of(Rest, cfg);
	const bool phone = cfg.style == 2;
	obs_data_set_double(d, "cam_w", phone ? cam.w * cfg.scale : 0.0);
	obs_data_set_double(d, "cam_h", phone ? cam.h * cfg.scale : 0.0);
	obs_data_set_double(d, "cam_top", phone ? cam.top * cfg.scale : 0.0);
	obs_source_update(filter, d);
}

// Dentro de la fuente que lleva el filtro (una escena), muestra solo "Notch: <estado>"
void Driver::showContent(obs_source_t *parent, int which) const
{
	obs_scene_t *scene = obs_group_or_scene_from_source(parent);
	if (!scene)
		return;
	for (int i = 0; i < COUNT; i++) {
		std::string name = std::string(CONTENT_PREFIX) + NAMES[i];
		obs_sceneitem_t *item = obs_scene_find_source_recursive(scene, name.c_str());
		if (item && obs_sceneitem_visible(item) != (i == which))
			obs_sceneitem_set_visible(item, i == which);
	}
}

} // namespace notch
