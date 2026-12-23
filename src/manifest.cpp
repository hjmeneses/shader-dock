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

#include "manifest.hpp"

#include <obs-module.h>
#include <util/platform.h>
#include <plugin-support.h>

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>

#include <curl/curl.h>

#include <algorithm>
#include <atomic>
#include <deque>
#include <thread>

namespace {
std::deque<ManifestEntry> entries; // deque: los punteros no cambian al agregar
// La lista anterior sigue viva hasta la siguiente recarga: el catálogo del dock guarda punteros
// a sus entradas y se reconstruye un momento después de recargar
std::deque<ManifestEntry> retired;

// La descarga usa libcurl (viene con OBS) y no Qt Network: OBS 33 ya no trae el backend TLS de Qt
const char *MANIFEST_URL = "https://raw.githubusercontent.com/hjmeneses/shader-dock/main/data/shaders.json";
const long FETCH_TIMEOUT_S = 15;
const size_t MAX_BYTES = 1024 * 1024;

std::thread worker;
std::atomic<bool> stopping{false};
QPointer<QObject> fetchOwner;    // solo se lee en el hilo de Qt
std::function<void()> onChanged; // idem

std::string lower(std::string s)
{
	for (auto &c : s)
		if (c >= 'A' && c <= 'Z')
			c = (char)(c - 'A' + 'a');
	return s;
}

bool spanish()
{
	const char *loc = obs_get_locale();
	return loc && loc[0] == 'e' && loc[1] == 's';
}
} // namespace

const std::string &ManifestEntry::display_label() const
{
	return spanish() || label_en.empty() ? label : label_en;
}

namespace {
// Lo que identifica una entrada al mezclar dos manifiestos: su repo y su primer archivo o tipo
std::string key(const ManifestEntry &e)
{
	const std::string &id = !e.files.empty() ? e.files[0] : !e.kinds.empty() ? e.kinds[0] : e.label;
	return e.repo + "|" + id + (e.packs.empty() ? std::string() : "|" + e.packs[0]);
}

// Lee un shaders.json; false si no existe o no es una lista válida
bool read(const char *path, std::vector<ManifestEntry> &out)
{
	char *text = path ? os_quick_read_utf8_file(path) : nullptr;
	if (!text)
		return false;
	QJsonParseError err;
	QJsonDocument doc = QJsonDocument::fromJson(QByteArray(text), &err);
	bfree(text);
	if (!doc.isArray()) {
		obs_log(LOG_WARNING, "%s: %s", path, err.errorString().toUtf8().constData());
		return false;
	}
	for (const QJsonValue v : doc.array()) {
		QJsonObject o = v.toObject();
		ManifestEntry e;
		e.repo = o["repo"].toString().toStdString();
		e.label = o["label"].toString().toStdString();
		e.label_en = o["label_en"].toString().toStdString();
		e.type = o["type"].toString().toStdString();
		e.duration = o["duration"].toDouble(0.0);
		for (const QJsonValue f : o["files"].toArray())
			e.files.push_back(lower(f.toString().toStdString()));
		for (const QJsonValue k : o["kinds"].toArray())
			e.kinds.push_back(k.toString().toStdString());
		for (const QJsonValue p : o["packs"].toArray())
			e.packs.push_back(p.toString().toStdString());
		e.power = o["power"].toString().toStdString();
		out.push_back(std::move(e));
	}
	return true;
}
} // namespace

namespace {
size_t on_data(char *data, size_t size, size_t count, void *user)
{
	auto *body = static_cast<std::string *>(user);
	size_t n = size * count;
	if (body->size() + n > MAX_BYTES)
		return 0; // corta: no es la lista
	body->append(data, n);
	return n;
}

int on_progress(void *, curl_off_t, curl_off_t, curl_off_t, curl_off_t)
{
	return stopping ? 1 : 0; // OBS se está cerrando
}

// En el hilo de descarga: deja el contenido en body, o el motivo del fallo en error
void download(std::string &body, std::string &error)
{
	CURL *curl = curl_easy_init();
	if (!curl) {
		error = "curl_easy_init failed";
		return;
	}
	char errbuf[CURL_ERROR_SIZE] = {};
	std::string agent = std::string("shader-dock/") + PLUGIN_VERSION;
	curl_easy_setopt(curl, CURLOPT_URL, MANIFEST_URL);
	curl_easy_setopt(curl, CURLOPT_USERAGENT, agent.c_str());
	curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
	curl_easy_setopt(curl, CURLOPT_FAILONERROR, 1L);
	curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
	curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 5L);
	curl_easy_setopt(curl, CURLOPT_TIMEOUT, FETCH_TIMEOUT_S);
	curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, errbuf);
	curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, on_data);
	curl_easy_setopt(curl, CURLOPT_WRITEDATA, &body);
	curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, on_progress);
	curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
	CURLcode rc = curl_easy_perform(curl);
	if (rc != CURLE_OK)
		error = errbuf[0] ? errbuf : curl_easy_strerror(rc);
	curl_easy_cleanup(curl);
}

// En el hilo de Qt: guarda la lista si cambió, recarga y avisa al dock
void apply_download(const std::string &body, const std::string &error)
{
	if (!error.empty()) {
		obs_log(LOG_INFO, "manifest: no update (%s)", error.c_str());
		return;
	}

	// Solo se guarda una lista que parezca válida: si GitHub devuelve otra cosa, queda la anterior
	QJsonDocument doc = QJsonDocument::fromJson(QByteArray::fromStdString(body));
	if (!doc.isArray() || doc.array().isEmpty() || !doc.array().first().toObject().contains("repo")) {
		obs_log(LOG_WARNING, "manifest: the downloaded list is not valid, keeping the current one");
		return;
	}

	char *dir = obs_module_config_path("");
	char *path = obs_module_config_path("shaders.json");
	char *old = os_quick_read_utf8_file(path);
	bool same = old && body == old;
	bfree(old);
	bool saved = false;
	if (!same) {
		os_mkdirs(dir);
		saved = os_quick_write_utf8_file_safe(path, body.c_str(), body.size(), false, "tmp", nullptr);
	}
	bfree(path);
	bfree(dir);

	if (same) {
		obs_log(LOG_INFO, "manifest: the list is up to date");
	} else if (!saved) {
		obs_log(LOG_WARNING, "manifest: could not save the downloaded list");
	} else {
		obs_log(LOG_INFO, "manifest: downloaded a new list (%d entries)", (int)doc.array().size());
		manifest::load();
		if (onChanged)
			onChanged();
	}
}
} // namespace

void manifest::load()
{
	retired = std::move(entries);
	entries.clear();

	// 1. El que viene con el plugin
	std::vector<ManifestEntry> list;
	char *path = obs_module_file("shaders.json");
	if (!read(path, list))
		obs_log(LOG_WARNING, "could not read the bundled shaders.json");
	bfree(path);

	// 2. El actualizado (tools/update-manifest), en la carpeta de configuración del usuario: así un
	//    shader nuevo no obliga a reinstalar el plugin. Sus entradas reemplazan a las del plugin con
	//    la misma clave y las nuevas se agregan; si luego se instala un plugin más nuevo, lo que
	//    traiga de más sigue apareciendo.
	std::vector<ManifestEntry> user;
	path = obs_module_config_path("shaders.json");
	if (read(path, user)) {
		for (auto &u : user) {
			bool replaced = false;
			for (auto &e : list)
				if (key(e) == key(u)) {
					e = u;
					replaced = true;
					break;
				}
			if (!replaced)
				list.push_back(u);
		}
		obs_log(LOG_INFO, "manifest: %zu entries from the updated shaders.json", user.size());
	}
	bfree(path);

	for (auto &e : list)
		entries.push_back(std::move(e));
	obs_log(LOG_INFO, "manifest: %zu shaders", entries.size());
}

void manifest::fetch(QObject *owner, std::function<void()> changed)
{
	if (worker.joinable())
		return;
	fetchOwner = owner;
	onChanged = std::move(changed);
	stopping = false;

	worker = std::thread([]() {
		std::string body, error;
		download(body, error);
		if (stopping)
			return;
		// Lo demás (guardar, recargar, avisar al dock) va en el hilo de Qt
		QMetaObject::invokeMethod(
			QCoreApplication::instance(),
			[body = std::move(body), error = std::move(error)]() {
				if (fetchOwner)
					apply_download(body, error);
			},
			Qt::QueuedConnection);
	});
}

void manifest::shutdown()
{
	stopping = true;
	if (worker.joinable())
		worker.join();
	onChanged = nullptr;
}

const ManifestEntry *manifest::by_file(const std::string &file_lower)
{
	for (const auto &e : entries)
		for (const auto &f : e.files)
			if (f == file_lower)
				return &e;
	return nullptr;
}

const ManifestEntry *manifest::by_kind(const std::string &kind, const std::string &pack)
{
	// Primero la entrada de ese pack; si no hay, la de reserva (sin packs)
	const ManifestEntry *fallback = nullptr;
	for (const auto &e : entries) {
		if (std::find(e.kinds.begin(), e.kinds.end(), kind) == e.kinds.end())
			continue;
		if (e.packs.empty()) {
			if (!fallback)
				fallback = &e;
		} else if (!pack.empty() && std::find(e.packs.begin(), e.packs.end(), pack) != e.packs.end()) {
			return &e;
		}
	}
	return fallback;
}
