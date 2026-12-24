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

#include "catalog.hpp"

#include <obs-frontend-api.h>

#include <cstring>

namespace {

const char *SHADER_FILTER = "shader_filter";
const char *EFFECT_3D = "3d_effect_filter";          // 3D Effect de Exeldro
const char *EFFECT_3D_2 = "3d_effect_2_filter";      // 3D Effect 2 (fork propio, convive con el original)
const char *BFX_ROTATION = "filter-bfx-3d-rotation"; // script Lua que trae OBS (frontend-tools)

std::string base_name_lower(const char *path)
{
	std::string s = path ? path : "";
	size_t cut = s.find_last_of("/\\");
	if (cut != std::string::npos)
		s = s.substr(cut + 1);
	for (auto &c : s)
		if (c >= 'A' && c <= 'Z')
			c = (char)(c - 'A' + 'a');
	return s;
}

bool has_value(obs_data_t *s, const char *name)
{
	return obs_data_has_user_value(s, name) || obs_data_has_default_value(s, name);
}

// Valores del ajuste "playback" de los packs con secuencia
enum { PLAYBACK_LOOP = 0, PLAYBACK_ONCE = 1, PLAYBACK_MANUAL = 2 };

bool has_value(obs_data_t *s, const std::string &name)
{
	return has_value(s, name.c_str());
}

// Un pack trae secuencia si tiene estos tres ajustes. Se reconoce por ellos y no por el catálogo: así
// sirven también los packs del usuario
bool pack_runs_sequence(obs_data_t *s, const std::string &prefix)
{
	return has_value(s, prefix + "playback") && has_value(s, prefix + "play") && has_value(s, prefix + "progress");
}

// Cada elemento de escena (en escenas y grupos) que muestra la fuente
template<typename F> void for_each_item_of(obs_source_t *source, F &&fn)
{
	struct Ctx {
		obs_source_t *source;
		F *fn;
	} ctx{source, &fn};
	auto visit = [](void *param, obs_source_t *container) {
		obs_scene_t *scene = obs_group_or_scene_from_source(container);
		if (scene)
			obs_scene_enum_items(
				scene,
				[](obs_scene_t *, obs_sceneitem_t *item, void *p) {
					auto *c = static_cast<Ctx *>(p);
					if (obs_sceneitem_get_source(item) == c->source)
						(*c->fn)(item);
					return true;
				},
				param);
		return true;
	};
	obs_enum_scenes(visit, &ctx);
}

// Fuentes propias (caja de voz, fuego, squircle…): un renglón para la fuente misma, sin filtro. El
// interruptor muestra u oculta sus elementos de escena, como el ojo de OBS.
void add_own_source(Catalog &cat, obs_source_t *source)
{
	if (obs_source_get_type(source) != OBS_SOURCE_TYPE_INPUT)
		return;
	const char *id = obs_source_get_unversioned_id(source);
	const ManifestEntry *entry = id ? manifest::by_kind(id, "") : nullptr;
	if (!entry || entry->type == "stinger")
		return;
	FilterItem it;
	it.entry = entry;
	it.own = true;
	it.is_source = true;
	it.detail = entry->repo;
	it.type = entry->type == "sequence" ? FilterType::Sequence : FilterType::Continuous;
	it.source = source;
	it.filter = source;
	it.source_name = obs_source_get_name(source);
	it.filter_name = it.source_name;
	it.key = it.source_name + '\x1f';
	read_state(it);
	cat.items.push_back(std::move(it));
}

void add_filters(Catalog &cat, obs_source_t *parent)
{
	struct Ctx {
		Catalog *cat;
		obs_source_t *parent;
		bool any;
	} ctx{&cat, parent, false};

	obs_source_enum_filters(
		parent,
		[](obs_source_t *, obs_source_t *filter, void *param) {
			auto *c = static_cast<Ctx *>(param);
			const char *id = obs_source_get_unversioned_id(filter);
			if (!id)
				return;

			FilterItem it;
			if (strcmp(id, EFFECT_3D) == 0 || strcmp(id, EFFECT_3D_2) == 0) {
				it.type = FilterType::Effect3D;
				it.own = true;
				it.second = strcmp(id, EFFECT_3D_2) == 0;
				it.detail = it.second ? "hjmeneses" : "Exeldro";
			} else if (strcmp(id, BFX_ROTATION) == 0) {
				it.type = FilterType::BfxRotation;
				it.own = true;
				it.detail = "BFX · script";
			} else {
				OBSDataAutoRelease s = obs_source_get_settings(filter);
				const ManifestEntry *native = manifest::by_kind(id, obs_data_get_string(s, "pack"));
				if (!native && strcmp(id, SHADER_FILTER) != 0)
					return;
				std::string file;
				if (!native && obs_data_get_bool(s, "from_file"))
					file = base_name_lower(obs_data_get_string(s, "shader_file_name"));
				const ManifestEntry *entry =
					native ? native : (file.empty() ? nullptr : manifest::by_file(file));
				if (entry && entry->type == "stinger")
					return;
				it.entry = entry;
				it.own = entry != nullptr;
				it.detail = entry ? entry->repo : file;
				if (entry)
					it.type = entry->type == "sequence"  ? FilterType::Sequence
						  : entry->type == "corners" ? FilterType::Corners
						  : entry->type == "notch"   ? FilterType::Notch
									     : FilterType::Continuous;
				else
					it.type = has_value(s, "progress") ? FilterType::Sequence
									   : FilterType::Continuous;
				const std::string pack = native ? obs_data_get_string(s, "pack") : "";
				if (it.type == FilterType::Continuous && !pack.empty() &&
				    pack_runs_sequence(s, pack + ".")) {
					it.type = FilterType::Sequence;
					it.self_run = true;
					it.prefix = pack + ".";
				}
			}

			it.source = c->parent;
			it.filter = filter;
			it.source_name = obs_source_get_name(c->parent);
			it.filter_name = obs_source_get_name(filter);
			it.key = it.source_name + '\x1f' + it.filter_name;
			read_state(it);
			c->cat->items.push_back(std::move(it));
			c->any = true;
		},
		&ctx);

	if (ctx.any)
		cat.parents.emplace_back(parent);
}

void add_children(Catalog &cat, obs_source_t *container)
{
	obs_scene_t *scene = obs_group_or_scene_from_source(container);
	if (!scene)
		return;
	auto &list = cat.children[obs_source_get_name(container)];
	obs_scene_enum_items(
		scene,
		[](obs_scene_t *, obs_sceneitem_t *item, void *param) {
			auto *l = static_cast<std::vector<std::string> *>(param);
			l->push_back(obs_source_get_name(obs_sceneitem_get_source(item)));
			return true;
		},
		&list);
	cat.containers.emplace_back(container);
}

// Los presets salen de la lista que el propio filtro arma en sus propiedades: así el dock no tiene que
// conocer los packs, y sirven también los que agregue el usuario
const char *PRESET_LIST = "preset";
const char *PRESET_BUTTON = "apply_preset";

std::vector<std::string> read_presets(obs_source_t *filter)
{
	std::vector<std::string> names;
	obs_properties_t *props = obs_source_properties(filter);
	obs_property_t *list = obs_properties_get(props, PRESET_LIST);
	if (list && obs_properties_get(props, PRESET_BUTTON) && obs_property_get_type(list) == OBS_PROPERTY_LIST &&
	    obs_property_list_format(list) == OBS_COMBO_FORMAT_STRING)
		for (size_t i = 0; i < obs_property_list_item_count(list); i++) {
			const char *name = obs_property_list_item_string(list, i);
			if (name && *name)
				names.push_back(name);
		}
	obs_properties_destroy(props);
	return names;
}

} // namespace

void apply_preset(FilterItem &it, const std::string &name)
{
	OBSDataAutoRelease d = obs_data_create();
	obs_data_set_string(d, PRESET_LIST, name.c_str());
	obs_source_update(it.filter, d);

	obs_properties_t *props = obs_source_properties(it.filter);
	if (obs_property_t *button = obs_properties_get(props, PRESET_BUTTON))
		obs_property_button_clicked(button, it.filter);
	obs_properties_destroy(props);
	obs_source_update_properties(it.filter); // por si la ventana de propiedades está abierta
	it.preset = name;
}

void set_power(FilterItem &it, bool on)
{
	if (!it.has_power)
		return;
	OBSDataAutoRelease d = obs_data_create();
	obs_data_set_bool(d, it.entry->power.c_str(), on);
	obs_source_update(it.filter, d);
	obs_source_update_properties(it.filter);
	it.power = on;
}

bool source_shown(obs_source_t *source)
{
	bool shown = false;
	for_each_item_of(source, [&](obs_sceneitem_t *item) { shown = shown || obs_sceneitem_visible(item); });
	return shown;
}

void show_source(obs_source_t *source, bool on)
{
	for_each_item_of(source, [&](obs_sceneitem_t *item) { obs_sceneitem_set_visible(item, on); });
}

void read_state(FilterItem &it)
{
	it.enabled = it.is_source ? source_shown(it.source) : obs_source_enabled(it.filter);
	OBSDataAutoRelease s = obs_source_get_settings(it.filter);
	if (it.entry && !it.entry->kinds.empty() && !it.is_source) {
		it.pack = obs_data_get_string(s, "pack");
		it.preset = obs_data_get_string(s, PRESET_LIST);
		// Solo si el filtro instalado trae ese ajuste: una versión anterior del pack no lo tiene
		it.has_power = !it.entry->power.empty() && has_value(s, it.entry->power.c_str());
		it.power = it.has_power && obs_data_get_bool(s, it.entry->power.c_str());
	}
	if (it.type != FilterType::Sequence)
		return;
	double d = obs_data_get_double(s, (it.prefix + "duration").c_str());
	it.duration = d > 0.0 ? d : (it.entry && it.entry->duration > 0.0 ? it.entry->duration : 8.0);
	it.progress = obs_data_get_double(s, (it.prefix + "progress").c_str());
	if (it.self_run) {
		const long long mode = obs_data_get_int(s, (it.prefix + "playback").c_str());
		it.auto_play = mode == PLAYBACK_LOOP;
		it.triggered = mode == PLAYBACK_ONCE;
		it.play = obs_data_get_bool(s, (it.prefix + "play").c_str());
		if (it.triggered)
			it.progress = 100.0; // ya corrió; mientras corre, la barra la lleva el dock
	} else {
		it.auto_play = has_value(s, "auto_play") ? obs_data_get_bool(s, "auto_play") : true;
	}
}

void set_progress(FilterItem &it, double progress, int loop)
{
	OBSDataAutoRelease d = obs_data_create();
	if (progress >= 0.0)
		obs_data_set_double(d, (it.prefix + "progress").c_str(), progress);
	if (loop >= 0 && it.self_run) {
		obs_data_set_int(d, (it.prefix + "playback").c_str(), loop ? PLAYBACK_LOOP : PLAYBACK_MANUAL);
		it.triggered = false;
	} else if (loop >= 0) {
		obs_data_set_bool(d, "auto_play", loop != 0);
	}
	obs_source_update(it.filter, d);
}

void trigger(FilterItem &it)
{
	if (!it.self_run)
		return;
	it.play = !it.play;
	it.triggered = true;
	OBSDataAutoRelease d = obs_data_create();
	obs_data_set_int(d, (it.prefix + "playback").c_str(), PLAYBACK_ONCE);
	obs_data_set_bool(d, (it.prefix + "play").c_str(), it.play);
	obs_source_update(it.filter, d);
	obs_source_update_properties(it.filter);
}

Catalog build_catalog()
{
	Catalog cat;
	std::set<obs_source_t *> seen;
	std::vector<obs_source_t *> order; // escenas (en el orden de OBS), grupos, fuentes

	struct obs_frontend_source_list scenes = {};
	obs_frontend_get_scenes(&scenes);
	for (size_t i = 0; i < scenes.sources.num; i++)
		if (seen.insert(scenes.sources.array[i]).second)
			order.push_back(scenes.sources.array[i]);
	const size_t from_frontend = order.size();

	// Grupos (y cualquier escena que no esté en la lista de arriba)
	struct EnumCtx {
		std::set<obs_source_t *> *seen;
		std::vector<obs_source_t *> *order;
	} ectx{&seen, &order};
	obs_enum_scenes(
		[](void *param, obs_source_t *src) {
			auto *c = static_cast<EnumCtx *>(param);
			if (c->seen->insert(src).second) {
				obs_source_get_ref(src);
				c->order->push_back(src);
			}
			return true;
		},
		&ectx);
	size_t scenes_and_groups = order.size();

	obs_enum_sources(
		[](void *param, obs_source_t *src) {
			auto *c = static_cast<EnumCtx *>(param);
			if (c->seen->insert(src).second) {
				obs_source_get_ref(src);
				c->order->push_back(src);
			}
			return true;
		},
		&ectx);

	for (size_t i = 0; i < order.size(); i++) {
		if (i < scenes_and_groups)
			add_children(cat, order[i]);
		add_own_source(cat, order[i]);
		add_filters(cat, order[i]);
	}

	// Las de la lista del frontend se liberan con la lista; las enumeradas, una por una
	for (size_t i = from_frontend; i < order.size(); i++)
		obs_source_release(order[i]);
	obs_frontend_source_list_free(&scenes);

	// Al final, sin ningún recorrido de OBS en curso: armar las propiedades vuelve a recorrer las fuentes
	for (auto &it : cat.items)
		if (!it.pack.empty())
			it.presets = read_presets(it.filter);
	return cat;
}

std::set<std::string> reach(const Catalog &cat, const std::string &root)
{
	std::set<std::string> seen;
	if (root.empty())
		return seen;
	std::vector<std::string> stack{root};
	while (!stack.empty()) {
		std::string n = stack.back();
		stack.pop_back();
		if (!seen.insert(n).second)
			continue;
		auto it = cat.children.find(n);
		if (it != cat.children.end())
			for (const auto &c : it->second)
				stack.push_back(c);
	}
	return seen;
}
