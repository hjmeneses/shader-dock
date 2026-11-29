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

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrl>

#include <deque>

namespace {
std::deque<ManifestEntry> entries; // deque: los punteros no cambian al agregar
// La lista anterior sigue viva hasta la siguiente recarga: el catálogo del dock guarda punteros
// a sus entradas y se reconstruye un momento después de recargar
std::deque<ManifestEntry> retired;

const char *MANIFEST_URL = "https://raw.githubusercontent.com/hjmeneses/shader-dock/main/data/shaders.json";
const int FETCH_TIMEOUT_MS = 15000;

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
	return e.repo + "|" + id;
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
		out.push_back(std::move(e));
	}
	return true;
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
	auto *net = new QNetworkAccessManager(owner);
	QNetworkRequest req{QUrl(MANIFEST_URL)};
	req.setTransferTimeout(FETCH_TIMEOUT_MS);
	req.setHeader(QNetworkRequest::UserAgentHeader, QByteArray("shader-dock/") + PLUGIN_VERSION);
	QNetworkReply *reply = net->get(req);

	QObject::connect(reply, &QNetworkReply::finished, owner, [net, reply, changed]() {
		reply->deleteLater();
		net->deleteLater();
		if (reply->error() != QNetworkReply::NoError) {
			obs_log(LOG_INFO, "manifest: no update (%s)", reply->errorString().toUtf8().constData());
			return;
		}
		QByteArray body = reply->readAll();

		// Solo se guarda una lista que parezca válida: si GitHub devuelve otra cosa, queda la anterior
		QJsonDocument doc = QJsonDocument::fromJson(body);
		if (!doc.isArray() || doc.array().isEmpty() || !doc.array().first().toObject().contains("repo")) {
			obs_log(LOG_WARNING, "manifest: the downloaded list is not valid, keeping the current one");
			return;
		}

		char *dir = obs_module_config_path("");
		char *path = obs_module_config_path("shaders.json");
		char *old = os_quick_read_utf8_file(path);
		bool same = old && body == QByteArray(old);
		bfree(old);
		bool saved = false;
		if (!same) {
			os_mkdirs(dir);
			saved = os_quick_write_utf8_file_safe(path, body.constData(), (size_t)body.size(), false,
							      "tmp", nullptr);
		}
		bfree(path);
		bfree(dir);

		if (same) {
			obs_log(LOG_INFO, "manifest: the list is up to date");
		} else if (!saved) {
			obs_log(LOG_WARNING, "manifest: could not save the downloaded list");
		} else {
			obs_log(LOG_INFO, "manifest: downloaded a new list (%d entries)", (int)doc.array().size());
			load();
			changed();
		}
	});
}

const ManifestEntry *manifest::by_file(const std::string &file_lower)
{
	for (const auto &e : entries)
		for (const auto &f : e.files)
			if (f == file_lower)
				return &e;
	return nullptr;
}

const ManifestEntry *manifest::by_kind(const std::string &kind)
{
	for (const auto &e : entries)
		for (const auto &k : e.kinds)
			if (k == kind)
				return &e;
	return nullptr;
}
