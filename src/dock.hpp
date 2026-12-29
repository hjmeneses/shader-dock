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

#pragma once

#include <obs.hpp>
#include <obs-frontend-api.h>

#include <QElapsedTimer>
#include <QPointer>
#include <QTimer>
#include <QWidget>

#include <array>
#include <atomic>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "catalog.hpp"
#include "widgets.hpp"
#include "pads.hpp"
#include "notch.hpp"

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFrame;
class QLabel;
class QScrollArea;
class QSlider;

class QToolButton;
class QVBoxLayout;

class ShaderDock : public QWidget {
	Q_OBJECT

public:
	explicit ShaderDock(QWidget *parent = nullptr);
	~ShaderDock() override;

	// Órdenes de otros programas (websocket.cpp), siempre en el hilo de Qt
	void wsGetEffects(obs_data_t *in, obs_data_t *out);
	void wsPlayEffect(obs_data_t *in, obs_data_t *out);
	void wsStopEffect(obs_data_t *in, obs_data_t *out);
	void wsSetEffectOn(obs_data_t *in, obs_data_t *out);

public slots:
	void scheduleRefresh();
	void refresh();
	void render();
	void filterChanged(quintptr filter);

private:
	struct Row {
		QPointer<QFrame> box;
		QPointer<Switch> enable;
		QPointer<QToolButton> play;
		QPointer<QSlider> slider;
		QPointer<QLabel> pct;
		QPointer<QCheckBox> loop;
		QPointer<PadBase> pad;
		std::array<QPointer<QToolButton>, notch::COUNT> states;
		// Notch options, kept to follow changes made outside the dock (OBS properties, websocket)
		QPointer<QComboBox> notchStyle;
		QPointer<QDoubleSpinBox> notchScale, notchBar;
		QPointer<QCheckBox> notchClock;
		// Schnusky FX
		QPointer<QToolButton> power;
		QPointer<QComboBox> preset;
	};
	// Secuencia en curso, para la barra: el filtro lo mueven Run (abajo) o el propio pack
	struct Anim {
		QElapsedTimer clock;
		double duration;
	};
	// Secuencia que mueve el dock. El paso lo da el hilo de video, uno por cuadro y con los segundos de
	// OBS: con un temporizador de Qt unos cuadros avanzaban más que otros y se veía a brincos
	struct Run {
		OBSWeakSource filter;
		double duration;
		double seconds = 0.0;
	};

	// Interfaz
	TabButton *tabFx;
	TabButton *tabGeo;
	QCheckBox *showOthers;
	QCheckBox *liveOnly;
	QScrollArea *scroll;
	QWidget *listHost = nullptr;
	DockColors colors;

	// Estado
	Catalog cat;
	std::map<std::string, Row> rows;
	std::map<std::string, Anim> anims;
	QTimer animTimer;
	QTimer refreshTimer;
	std::vector<OBSSignal> sourceSignals;         // de las fuentes del catálogo (se rehacen con él)
	std::map<std::string, notch::Driver> notches; // por filtro; sobreviven a los refrescos del catálogo
	QElapsedTimer clock;                          // segundos del dock para resortes y estados temporales
	double lastTick = 0.0;
	// Reloj de OBS para los notch que lo usan: el tick de OBS (hilo de video) suma sus segundos y pide
	// un paso al hilo de Qt; los resortes solo se tocan en el hilo de Qt
	std::atomic<int64_t> obsPendingNs{0}; // segundos de OBS aún sin aplicar, en ns
	std::atomic<bool> obsStepQueued{false};
	std::atomic<bool> obsWanted{false}; // algún notch con reloj de OBS se está moviendo
	std::mutex runsMutex;               // runs: lo usan el hilo de Qt y el de video
	std::map<std::string, Run> runs;
	void stepRuns(double seconds); // hilo de video
	void stopRun(const std::string &key);
	static void onObsTick(void *data, float seconds);
	void obsStep();
	void wakeObsClock();
	void syncNotch(const FilterItem &it);
	std::array<obs_hotkey_id, notch::COUNT + 1> hotkeys; // un atajo por estado y abrir/cerrar
	std::string program, preview;

	QFrame *buildFilter(FilterItem &it);
	QWidget *emptyCard(const QString &title, const QString &text);
	FilterItem *find(const std::string &key);
	static QString labelOf(const FilterItem &it);
	FilterItem *wsFind(obs_data_t *in, obs_data_t *out);
	void wsDescribe(const FilterItem &it, obs_data_t *d);
	void wsFresh();
	void showRow(const FilterItem &it);
	void setPlaying(const std::string &key, bool playing);

	// Acciones sobre el filtro
	void setEnabled(FilterItem &it, bool on);
	void play(FilterItem &it);
	void startAnim(FilterItem &it);
	void stop(const std::string &key);
	void stopPlaying(FilterItem &it);
	void stopAll();
	void jump(FilterItem &it, double p);
	void setLoop(FilterItem &it, bool on);
	void animate();
	void startTimer();

	// Notch
	double now() const { return clock.elapsed() / 1000.0; }
	void syncNotches();
	void notchGo(const std::string &key, int which); // which = notch::COUNT: abrir/cerrar
	void notchAll(int which);
	void showNotch(const std::string &key);
	void registerHotkeys();
	static void onHotkey(void *data, obs_hotkey_id id, obs_hotkey_t *hotkey, bool pressed);

	void updateLive();
	void applyStyle();
	bool geoTab() const { return tabGeo->isChecked(); }
	void clearCatalog();
	void loadConfig();
	void saveConfig();

	static void frontendEvent(enum obs_frontend_event event, void *data);
	static void onStructure(void *data, calldata_t *cd);
	static void onFilterSignal(void *data, calldata_t *cd);
	static void onItemVisible(void *data, calldata_t *cd);
	static void onSourceUpdate(void *data, calldata_t *cd);
	bool alive = true;
};
