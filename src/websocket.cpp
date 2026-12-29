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

#include "websocket.hpp"
#include "dock.hpp"

#include <obs-module.h>
#include <plugin-support.h>

#include <QCoreApplication>
#include <QThread>

#include <cassert>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <memory>
#include <mutex>

#include <obs-websocket-api.h>

namespace {

const char *VENDOR = "shader-dock";
const char *CLOSING = "Shader Dock is busy or closing";

// Lo que espera el hilo de obs-websocket. Al cerrar OBS, el hilo de Qt deja de atender mensajes y espera a
// que obs-websocket termine: sin límite, los dos se quedarían esperando
const auto WAIT = std::chrono::seconds(3);

QPointer<ShaderDock> target; // solo se usa en el hilo de Qt

using Action = void (ShaderDock::*)(obs_data_t *in, obs_data_t *out);

void fail(obs_data_t *out, const char *error)
{
	obs_data_set_bool(out, "ok", false);
	obs_data_set_string(out, "error", error);
}

void run(Action action, obs_data_t *in, obs_data_t *out)
{
	if (target)
		(target->*action)(in, out);
	else
		fail(out, CLOSING);
}

// Un pedido en camino al hilo de Qt. Lleva sus propios datos: si se acaba el tiempo, los de obs-websocket ya
// no existen cuando le toque
struct Job {
	std::mutex mutex;
	std::condition_variable done;
	enum { Waiting, Running, Done, Dropped } state = Waiting;
	OBSDataAutoRelease in = obs_data_create();
	OBSDataAutoRelease out = obs_data_create();
};

void dispatch(Action action, obs_data_t *in, obs_data_t *out)
{
	QCoreApplication *app = QCoreApplication::instance();
	if (!app) {
		fail(out, CLOSING);
		return;
	}
	// Otro plugin puede hacer el pedido desde el hilo de Qt: esperarse a sí mismo lo trabaría
	if (QThread::currentThread() == app->thread()) {
		run(action, in, out);
		return;
	}

	auto job = std::make_shared<Job>();
	if (in)
		obs_data_apply(job->in, in);
	QMetaObject::invokeMethod(
		app,
		[job, action] {
			{
				std::lock_guard<std::mutex> lock(job->mutex);
				if (job->state == Job::Dropped)
					return; // ya se respondió con error: no hacerlo tarde
				job->state = Job::Running;
			}
			run(action, job->in, job->out);
			std::lock_guard<std::mutex> lock(job->mutex);
			job->state = Job::Done;
			job->done.notify_one();
		},
		Qt::QueuedConnection);

	std::unique_lock<std::mutex> lock(job->mutex);
	if (job->done.wait_for(lock, WAIT, [&] { return job->state == Job::Done; })) {
		obs_data_apply(out, job->out);
		return;
	}
	if (job->state == Job::Waiting)
		job->state = Job::Dropped;
	fail(out, CLOSING);
}

struct Request {
	const char *name;
	obs_websocket_request_callback_function callback;
};

template<Action action> void on_request(obs_data_t *in, obs_data_t *out, void *)
{
	dispatch(action, in, out);
}

const Request REQUESTS[] = {
	{"GetEffects", on_request<&ShaderDock::wsGetEffects>},
	{"PlayEffect", on_request<&ShaderDock::wsPlayEffect>},
	{"StopEffect", on_request<&ShaderDock::wsStopEffect>},
	{"SetEffectOn", on_request<&ShaderDock::wsSetEffectOn>},
};

} // namespace

void websocket::start(ShaderDock *dock)
{
	target = dock;
	obs_websocket_vendor vendor = obs_websocket_register_vendor(VENDOR);
	if (!vendor) {
		obs_log(LOG_INFO, "websocket: obs-websocket is not available, no external requests");
		return;
	}
	for (const Request &r : REQUESTS)
		if (!obs_websocket_vendor_register_request(vendor, r.name, r.callback, nullptr))
			obs_log(LOG_WARNING, "websocket: could not register %s", r.name);
	obs_log(LOG_INFO, "websocket: requests ready (vendor \"%s\")", VENDOR);
}

/* ------------------------------------------------------------------ las órdenes, en el hilo de Qt */

namespace {
bool is_on(const FilterItem &it)
{
	return it.enabled && (!it.has_power || it.power);
}
} // namespace

void ShaderDock::wsDescribe(const FilterItem &it, obs_data_t *d)
{
	obs_data_set_string(d, "source", it.source_name.c_str());
	obs_data_set_string(d, "filter", it.is_source ? "" : it.filter_name.c_str());
	obs_data_set_string(d, "name", labelOf(it).toUtf8().constData());
	const bool sequence = it.type == FilterType::Sequence;
	obs_data_set_string(d, "type",
			    sequence                       ? "sequence"
			    : it.geometry()                ? "geometry"
			    : it.type == FilterType::Notch ? "notch"
							   : "continuous");
	obs_data_set_bool(d, "on", is_on(it));
	obs_data_set_bool(d, "live", reach(cat, program).count(it.source_name) != 0);
	obs_data_set_bool(d, "animatedPower", it.has_power);
	if (!it.preset.empty())
		obs_data_set_string(d, "preset", it.preset.c_str());
	if (sequence) {
		obs_data_set_bool(d, "playing", anims.count(it.key) != 0);
		obs_data_set_bool(d, "loop", it.auto_play);
		obs_data_set_double(d, "progress", it.progress);
		obs_data_set_double(d, "duration", it.duration);
	}
}

// Los cambios de estructura se juntan 250 ms: quien acaba de crear un filtro no tiene por qué esperar
void ShaderDock::wsFresh()
{
	if (!refreshTimer.isActive())
		return;
	refreshTimer.stop();
	refresh();
}

// El efecto que piden: "source" y "filter", o solo uno de los dos si alcanza para no confundirse. Un
// "filter" vacío, como lo da GetEffects, es la fuente misma y no sus filtros
FilterItem *ShaderDock::wsFind(obs_data_t *in, obs_data_t *out)
{
	wsFresh();
	const std::string source = in ? obs_data_get_string(in, "source") : "";
	const std::string filter = in ? obs_data_get_string(in, "filter") : "";
	const bool itself = in && filter.empty() && obs_data_has_user_value(in, "filter");
	if (source.empty() && filter.empty()) {
		fail(out, "Missing \"source\" or \"filter\"");
		return nullptr;
	}
	FilterItem *found = nullptr;
	for (auto &it : cat.items) {
		if (!source.empty() && it.source_name != source)
			continue;
		if (!filter.empty() && (it.is_source || it.filter_name != filter))
			continue;
		if (itself && !it.is_source)
			continue;
		if (found) {
			fail(out, "More than one effect matches: give both \"source\" and \"filter\"");
			return nullptr;
		}
		found = &it;
	}
	if (!found)
		fail(out, "No effect matches");
	return found;
}

void ShaderDock::wsGetEffects(obs_data_t *in, obs_data_t *out)
{
	wsFresh();
	const bool live = in && obs_data_get_bool(in, "live");
	const std::set<std::string> onAir = reach(cat, program);
	OBSDataArrayAutoRelease list = obs_data_array_create();
	for (const auto &it : cat.items) {
		if (live && !onAir.count(it.source_name))
			continue;
		OBSDataAutoRelease d = obs_data_create();
		wsDescribe(it, d);
		obs_data_array_push_back(list, d);
	}
	obs_data_set_bool(out, "ok", true);
	obs_data_set_array(out, "effects", list);
}

void ShaderDock::wsPlayEffect(obs_data_t *in, obs_data_t *out)
{
	FilterItem *it = wsFind(in, out);
	if (!it)
		return;
	if (it->type != FilterType::Sequence) {
		fail(out, "This effect is not a sequence");
		return;
	}
	play(*it);
	obs_data_set_bool(out, "ok", true);
	wsDescribe(*it, out);
}

// También quita el bucle: quien pide detener espera que deje de moverse
void ShaderDock::wsStopEffect(obs_data_t *in, obs_data_t *out)
{
	FilterItem *it = wsFind(in, out);
	if (!it)
		return;
	if (it->type != FilterType::Sequence) {
		fail(out, "This effect is not a sequence");
		return;
	}
	if (anims.count(it->key))
		stopPlaying(*it);
	else if (it->auto_play)
		setLoop(*it, false);
	obs_data_set_bool(out, "ok", true);
	wsDescribe(*it, out);
}

// Sin "on", cambia al contrario. Si el efecto se enciende y apaga con animación, se usa esa
void ShaderDock::wsSetEffectOn(obs_data_t *in, obs_data_t *out)
{
	FilterItem *it = wsFind(in, out);
	if (!it)
		return;
	bool on = !is_on(*it);
	if (obs_data_has_user_value(in, "on")) {
		obs_data_item_t *value = obs_data_item_byname(in, "on");
		const bool boolean = obs_data_item_gettype(value) == OBS_DATA_BOOLEAN;
		obs_data_item_release(&value);
		if (!boolean) {
			fail(out, "\"on\" must be true or false"); // un texto se leería siempre como false
			return;
		}
		on = obs_data_get_bool(in, "on");
	}
	if (it->has_power) {
		if (it->power != on)
			set_power(*it, on);
		if (on && !it->enabled)
			setEnabled(*it, true);
		showRow(*it);
	} else if (it->enabled != on) {
		setEnabled(*it, on);
	}
	obs_data_set_bool(out, "ok", true);
	wsDescribe(*it, out);
}
