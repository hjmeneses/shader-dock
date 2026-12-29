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

/*
 * El dock: lista los filtros de shader propios de todas las escenas y fuentes, agrupados por
 * fuente (la escena al aire primero), con controles para cada uno. Habla directo con libobs:
 * lee y cambia los ajustes del filtro, y escucha las señales de OBS para estar al día.
 *
 * Las señales llegan desde cualquier hilo; todo lo que toca la interfaz se pasa al hilo de Qt
 * con QMetaObject::invokeMethod (en cola).
 */

#include "dock.hpp"

#include <obs-module.h>
#include <util/platform.h>
#include <plugin-support.h>

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSlider>
#include <QStyle>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>

namespace {

const int TICK_MS = 16;     // la barra de Progreso y los resortes del notch, ~60 veces por segundo
const int REFRESH_MS = 250; // se juntan los cambios de estructura que llegan seguidos

QString T(const char *key)
{
	return QString::fromUtf8(obs_module_text(key));
}

QString fmt(double n)
{
	return QString::number(std::round(n * 10.0) / 10.0);
}

QLabel *named(const QString &text, const char *name)
{
	auto *l = new QLabel(text);
	l->setObjectName(name);
	return l;
}

// Vuelve a aplicar la hoja de estilos tras cambiar una propiedad dinámica
void repolish(QWidget *w)
{
	w->style()->unpolish(w);
	w->style()->polish(w);
	for (QWidget *c : w->findChildren<QWidget *>()) {
		c->style()->unpolish(c);
		c->style()->polish(c);
	}
}

// Sin rueda: al recorrer la lista del dock con el mouse encima cambiaría el preset, quizá al aire
class PresetCombo : public QComboBox {
public:
	using QComboBox::QComboBox;

protected:
	void wheelEvent(QWheelEvent *e) override { e->ignore(); }
};

const char *hotkey_name(int i)
{
	return i < notch::COUNT ? notch::HOTKEYS[i] : "notch_toggle";
}

const char *const STRUCTURE_SIGNALS[] = {"source_create", "source_remove", "source_rename", "source_filter_add",
					 "source_filter_remove"};

} // namespace

/* ------------------------------------------------------------------ armado */

ShaderDock::ShaderDock(QWidget *parent) : QWidget(parent)
{
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(0, 0, 0, 0);
	root->setSpacing(0);

	// Arriba: pestañas y opciones, separadas de la lista por una línea
	auto *top = new QFrame(this);
	top->setObjectName("sdTop");
	auto *tl = new QVBoxLayout(top);
	tl->setContentsMargins(8, 4, 8, 4);
	tl->setSpacing(2);
	auto *tabRow = new QHBoxLayout();
	tabRow->setSpacing(2);
	tabFx = new TabButton(T("TabFx"), top);
	tabGeo = new TabButton(T("TabGeo"), top);
	tabFx->setChecked(true);
	tabRow->addWidget(tabFx);
	tabRow->addWidget(tabGeo);
	tl->addLayout(tabRow);
	auto *opts = new QHBoxLayout();
	opts->setSpacing(14); // sin esto hereda los 2 px de las pestañas y las casillas quedan pegadas
	showOthers = new QCheckBox(T("ShowOthers"), top);
	liveOnly = new QCheckBox(T("LiveOnly"), top);
	showOthers->setObjectName("sdOption");
	liveOnly->setObjectName("sdOption");
	liveOnly->setToolTip(T("LiveOnlyTip"));
	opts->addWidget(showOthers);
	opts->addWidget(liveOnly);
	opts->addStretch(1);
	tl->addLayout(opts);
	root->addWidget(top);

	scroll = new QScrollArea(this);
	scroll->setObjectName("sdScroll");
	scroll->setWidgetResizable(true);
	scroll->setFrameShape(QFrame::NoFrame);
	scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	root->addWidget(scroll, 1);

	applyStyle();
	clock.start();
	registerHotkeys();
	loadConfig();
	for (TabButton *t : {tabFx, tabGeo})
		connect(t, &TabButton::toggled, this, [this](bool on) {
			if (!on)
				return;
			saveConfig();
			render();
		});
	connect(showOthers, &QCheckBox::toggled, this, [this] {
		saveConfig();
		render();
	});
	connect(liveOnly, &QCheckBox::toggled, this, [this] {
		saveConfig();
		render();
	});

	animTimer.setInterval(TICK_MS);
	animTimer.setTimerType(Qt::PreciseTimer);
	connect(&animTimer, &QTimer::timeout, this, &ShaderDock::animate);
	refreshTimer.setSingleShot(true);
	refreshTimer.setInterval(REFRESH_MS);
	connect(&refreshTimer, &QTimer::timeout, this, &ShaderDock::refresh);

	signal_handler_t *sh = obs_get_signal_handler();
	for (const char *s : STRUCTURE_SIGNALS)
		signal_handler_connect(sh, s, onStructure, this);
	signal_handler_connect(sh, "source_update", onSourceUpdate, this);
	obs_frontend_add_event_callback(frontendEvent, this);
	obs_add_tick_callback(onObsTick, this);

	render();
	scheduleRefresh();

	// Shaders nuevos sin reinstalar: la lista del repo se baja al abrir OBS
	manifest::fetch(this, [this]() { scheduleRefresh(); });
}

ShaderDock::~ShaderDock()
{
	alive = false;
	obs_remove_tick_callback(onObsTick, this);
	signal_handler_t *sh = obs_get_signal_handler();
	for (const char *s : STRUCTURE_SIGNALS)
		signal_handler_disconnect(sh, s, onStructure, this);
	signal_handler_disconnect(sh, "source_update", onSourceUpdate, this);
	obs_frontend_remove_event_callback(frontendEvent, this);
	for (obs_hotkey_id id : hotkeys)
		if (id != OBS_INVALID_HOTKEY_ID)
			obs_hotkey_unregister(id);
	clearCatalog();
}

/* ------------------------------------------------------------------ señales de OBS */

void ShaderDock::onStructure(void *data, calldata_t *)
{
	QMetaObject::invokeMethod(static_cast<ShaderDock *>(data), "scheduleRefresh", Qt::QueuedConnection);
}

void ShaderDock::onFilterSignal(void *data, calldata_t *cd)
{
	auto src = (quintptr)calldata_ptr(cd, "source");
	QMetaObject::invokeMethod(static_cast<ShaderDock *>(data), "filterChanged", Qt::QueuedConnection,
				  Q_ARG(quintptr, src));
}

// El ojo de una fuente propia cambió (en OBS o desde el dock): se vuelve a leer su renglón
void ShaderDock::onItemVisible(void *data, calldata_t *cd)
{
	auto *item = static_cast<obs_sceneitem_t *>(calldata_ptr(cd, "item"));
	if (!item)
		return;
	auto src = (quintptr)obs_sceneitem_get_source(item);
	QMetaObject::invokeMethod(static_cast<ShaderDock *>(data), "filterChanged", Qt::QueuedConnection,
				  Q_ARG(quintptr, src));
}

void ShaderDock::onSourceUpdate(void *data, calldata_t *cd)
{
	obs_source_t *src = static_cast<obs_source_t *>(calldata_ptr(cd, "source"));
	if (!src || obs_source_get_type(src) != OBS_SOURCE_TYPE_FILTER)
		return;
	QMetaObject::invokeMethod(static_cast<ShaderDock *>(data), "filterChanged", Qt::QueuedConnection,
				  Q_ARG(quintptr, (quintptr)src));
}

void ShaderDock::frontendEvent(enum obs_frontend_event event, void *data)
{
	auto *d = static_cast<ShaderDock *>(data);
	switch (event) {
	case OBS_FRONTEND_EVENT_FINISHED_LOADING:
	case OBS_FRONTEND_EVENT_SCENE_LIST_CHANGED:
	case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGED:
		d->scheduleRefresh();
		break;
	case OBS_FRONTEND_EVENT_SCENE_CHANGED:
	case OBS_FRONTEND_EVENT_PREVIEW_SCENE_CHANGED:
	case OBS_FRONTEND_EVENT_STUDIO_MODE_ENABLED:
	case OBS_FRONTEND_EVENT_STUDIO_MODE_DISABLED:
		d->updateLive();
		d->render();
		break;
	case OBS_FRONTEND_EVENT_THEME_CHANGED:
		d->applyStyle();
		d->render();
		break;
	case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CLEANUP:
	case OBS_FRONTEND_EVENT_EXIT:
		// Hay que soltar las referencias antes de que OBS libere la colección
		if (event == OBS_FRONTEND_EVENT_EXIT)
			d->saveConfig(); // guarda los atajos del notch
		d->refreshTimer.stop();
		d->stopAll();
		d->notches.clear();
		d->clearCatalog();
		d->render();
		break;
	default:
		break;
	}
}

/* ------------------------------------------------------------------ catálogo */

void ShaderDock::clearCatalog()
{
	sourceSignals.clear(); // antes que las referencias: desconectar necesita la fuente viva
	cat = Catalog();
	rows.clear();
}

void ShaderDock::scheduleRefresh()
{
	if (alive)
		refreshTimer.start();
}

void ShaderDock::refresh()
{
	sourceSignals.clear();
	cat = build_catalog();

	for (const auto &c : cat.containers) {
		signal_handler_t *sh = obs_source_get_signal_handler(c);
		sourceSignals.emplace_back(sh, "item_add", onStructure, this);
		sourceSignals.emplace_back(sh, "item_remove", onStructure, this);
		sourceSignals.emplace_back(sh, "item_visible", onItemVisible, this); // fuentes propias
	}
	for (const auto &p : cat.parents)
		sourceSignals.emplace_back(obs_source_get_signal_handler(p), "reorder_filters", onStructure, this);
	// Los filtros son fuentes privadas: su "source_update" no llega a la señal global, así que los cambios
	// hechos fuera del dock (propiedades de OBS, websocket) se escuchan en la señal "update" de cada filtro
	for (const auto &it : cat.items) {
		signal_handler_t *fsh = obs_source_get_signal_handler(it.filter);
		sourceSignals.emplace_back(fsh, "enable", onFilterSignal, this);
		sourceSignals.emplace_back(fsh, "update", onFilterSignal, this);
	}

	// Animaciones de filtros que ya no existen (el reloj se detiene solo en el siguiente paso)
	for (auto a = anims.begin(); a != anims.end();) {
		if (find(a->first)) {
			++a;
			continue;
		}
		stopRun(a->first);
		a = anims.erase(a);
	}
	syncNotches();
	// Las que siguen: el filtro sigue en Progreso animado, no en lo que se leyó
	for (auto &a : anims)
		if (FilterItem *it = find(a.first))
			it->auto_play = false;

	updateLive();
	render();
}

// Colores del tema de OBS + el estilo del dock HTML
void ShaderDock::applyStyle()
{
	colors = DockColors::from(palette());
	setStyleSheet(dock_stylesheet(colors));
}

void ShaderDock::updateLive()
{
	OBSSourceAutoRelease p = obs_frontend_get_current_scene();
	program = p ? obs_source_get_name(p) : "";
	preview.clear();
	if (obs_frontend_preview_program_mode_active()) {
		OBSSourceAutoRelease v = obs_frontend_get_current_preview_scene();
		preview = v ? obs_source_get_name(v) : "";
	}
}

FilterItem *ShaderDock::find(const std::string &key)
{
	for (auto &it : cat.items)
		if (it.key == key)
			return &it;
	return nullptr;
}

void ShaderDock::filterChanged(quintptr filter)
{
	for (auto &it : cat.items) {
		if ((quintptr)it.filter.Get() != filter)
			continue;
		double progress = it.progress;
		const std::string pack = it.pack;
		const bool play = it.play;
		read_state(it);
		if (it.pack != pack)
			scheduleRefresh(); // otro pack: cambian el nombre, los presets y el encendido
		// Pack que corre solo: lo pueden disparar o detener desde sus propiedades o con su atajo
		if (it.self_run && !it.triggered)
			stop(it.key);
		else if (it.self_run && it.play != play && it.pack == pack)
			startAnim(it);
		if (anims.count(it.key)) {
			if (!it.self_run || it.play == play)
				it.progress = progress; // manda la animación
			it.auto_play = false;
		}
		showRow(it);
		syncNotch(it);
		// Si los sliders de OBS cambian la geometría, el pad se pone al día (salvo mientras se arrastra)
		auto r = rows.find(it.key);
		if (r != rows.end() && r->second.pad && !r->second.pad->dragging())
			r->second.pad->reload();
	}
}

// Ajustes del notch cambiados fuera del dock (propiedades de OBS, websocket): el driver y los controles
// se ponen al día. Los cambios del propio dock llegan aquí ya iguales y no hacen nada.
void ShaderDock::syncNotch(const FilterItem &it)
{
	if (it.type != FilterType::Notch)
		return;
	auto n = notches.find(it.key);
	if (n == notches.end())
		return;
	const notch::Config c = notch::Config::read(it.filter);
	const notch::Config &cur = n->second.config();
	if (c.style == cur.style && c.scale == cur.scale && c.bar == cur.bar && c.obsClock == cur.obsClock &&
	    c.hudSecs == cur.hudSecs && c.alertSecs == cur.alertSecs && c.reduceMotion == cur.reduceMotion)
		return;
	n->second.setConfig(c);
	startTimer();
	wakeObsClock();

	auto r = rows.find(it.key);
	if (r == rows.end())
		return;
	Row &row = r->second;
	if (row.notchStyle) {
		QSignalBlocker b(row.notchStyle);
		row.notchStyle->setCurrentIndex(c.style);
	}
	if (row.notchScale) {
		QSignalBlocker b(row.notchScale);
		row.notchScale->setValue(c.scale);
	}
	if (row.notchBar) {
		QSignalBlocker b(row.notchBar);
		row.notchBar->setValue(c.bar);
	}
	if (row.notchClock) {
		QSignalBlocker b(row.notchClock);
		row.notchClock->setChecked(c.obsClock);
	}
}

/* ------------------------------------------------------------------ lista vacía */

// Tarjeta para cuando no hay nada que mostrar: el dibujo en el color del texto, el aviso y un
// botón que abre los filtros de la fuente seleccionada en la escena al aire (o de la escena)
QWidget *ShaderDock::emptyCard(const QString &title, const QString &text)
{
	auto *card = new QFrame();
	card->setObjectName("sdCard");
	auto *v = new QVBoxLayout(card);
	v->setContentsMargins(20, 24, 20, 22);
	v->setSpacing(10);

	auto *art = new QLabel();
	art->setAlignment(Qt::AlignCenter);
	art->setPixmap(empty_art(96, devicePixelRatioF()));
	v->addWidget(art);

	auto *head = named(title, "sdEmptyTitle");
	head->setAlignment(Qt::AlignCenter);
	head->setWordWrap(true);
	v->addWidget(head);

	auto *body = named(text, "sdEmpty");
	body->setAlignment(Qt::AlignCenter);
	body->setWordWrap(true);
	v->addWidget(body);

	auto *add = new QPushButton(T("AddFilter"));
	add->setObjectName("sdAdd");
	add->setCursor(Qt::PointingHandCursor);
	add->setToolTip(T("AddFilterTip"));
	connect(add, &QPushButton::clicked, this, [] {
		OBSSourceAutoRelease scene = obs_frontend_get_current_scene();
		if (!scene)
			return;
		obs_source_t *target = scene;
		obs_sceneitem_t *picked = nullptr;
		obs_scene_enum_items(
			obs_scene_from_source(scene),
			[](obs_scene_t *, obs_sceneitem_t *item, void *param) {
				if (!obs_sceneitem_selected(item))
					return true;
				*static_cast<obs_sceneitem_t **>(param) = item;
				return false;
			},
			&picked);
		if (picked)
			target = obs_sceneitem_get_source(picked);
		obs_frontend_open_source_filters(target);
	});
	auto *row = new QHBoxLayout();
	row->addStretch(1);
	row->addWidget(add);
	row->addStretch(1);
	v->addSpacing(4);
	v->addLayout(row);
	return card;
}

/* ------------------------------------------------------------------ lista */

void ShaderDock::render()
{
	if (!alive)
		return;
	int scrollPos = scroll->verticalScrollBar()->value();
	rows.clear();

	std::set<std::string> onAir = reach(cat, program);
	std::set<std::string> inPreview = reach(cat, preview);
	for (const auto &n : onAir)
		inPreview.erase(n);
	auto rank = [&](const FilterItem &i) {
		return onAir.count(i.source_name) ? 0 : inPreview.count(i.source_name) ? 1 : 2;
	};

	// Con "Solo escena en vivo", cada pestaña muestra solo lo de la escena al aire (y la de vista
	// previa); si no tiene nada, la pestaña queda vacía con un aviso de cuántos hay fuera.
	size_t offAir[2] = {0, 0};
	auto forTab = [&](bool geo) {
		std::vector<FilterItem *> list;
		for (auto &i : cat.items) {
			if (!(i.own || showOthers->isChecked()) || i.geometry() != geo)
				continue;
			if (liveOnly->isChecked() && rank(i) == 2)
				offAir[geo]++;
			else
				list.push_back(&i);
		}
		return list;
	};
	auto fx = forTab(false);
	auto geoList = forTab(true);
	tabFx->setCount((int)fx.size());
	tabGeo->setCount((int)geoList.size());

	const bool geo = geoTab();
	std::vector<FilterItem *> visible = geo ? geoList : fx;
	std::stable_sort(visible.begin(), visible.end(),
			 [&](FilterItem *a, FilterItem *b) { return rank(*a) < rank(*b); });
	// La marca solo sirve si distingue algo: si todo lo visible está al aire, no se pone
	const bool mark = !std::all_of(visible.begin(), visible.end(), [&](FilterItem *i) { return rank(*i) == 0; });

	auto *host = new QWidget();
	host->setObjectName("sdList");
	auto *list = new QVBoxLayout(host);
	list->setContentsMargins(8, 8, 8, 8);
	list->setSpacing(8);

	if (visible.empty()) {
		QString title, text;
		if (offAir[geo]) {
			title = geo ? T("NoLiveGeometry") : T("NoLiveShaders");
			text = T("OffAirHidden").arg(offAir[geo]);
		} else if (geo) {
			title = T("NoGeometry");
			text = T("AddGeometry");
		} else {
			size_t total = 0;
			for (const auto &i : cat.items)
				total += !i.geometry();
			size_t hidden = total - visible.size();
			title = T("NoShaders");
			text = hidden ? T("HiddenOthers").arg(hidden) : T("AddOne");
		}
		list->addWidget(emptyCard(title, text));
	}

	// Agrupados por fuente, en el orden en que aparecen
	std::vector<std::pair<std::string, std::vector<FilterItem *>>> groups;
	for (auto *it : visible) {
		auto g =
			std::find_if(groups.begin(), groups.end(), [&](auto &p) { return p.first == it->source_name; });
		if (g == groups.end()) {
			groups.push_back({it->source_name, {}});
			g = groups.end() - 1;
		}
		g->second.push_back(it);
	}

	for (auto &[sourceName, group] : groups) {
		// Tarjeta: banda con el nombre de la fuente y un renglón por filtro
		int r = rank(*group.front());
		const char *live = mark && r == 0 ? "air" : mark && r == 1 ? "preview" : "";
		auto *card = new QFrame();
		card->setObjectName("sdCard");
		card->setProperty("live", live);
		auto *cl = new QVBoxLayout(card);
		cl->setContentsMargins(1, 1, 1, 1);
		cl->setSpacing(0);

		auto *head = new QFrame();
		head->setObjectName("sdCardHead");
		auto *hl = new QHBoxLayout(head);
		hl->setContentsMargins(10, 5, 8, 5);
		hl->setSpacing(6);
		QString name = QString::fromStdString(sourceName);
		auto *title = named(name.toUpper(), "sdCardTitle");
		QFont tf = title->font();
		tf.setLetterSpacing(QFont::PercentageSpacing, 106);
		title->setFont(tf);
		title->setToolTip(name);
		title->setMinimumWidth(10);
		title->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
		hl->addWidget(title, 1);
		if (*live) {
			auto *b = named(T(r == 0 ? "OnAir" : "InPreview"), "sdBadge");
			b->setProperty("live", live);
			hl->addWidget(b);
		}
		cl->addWidget(head);

		bool first = true;
		for (auto *it : group) {
			QFrame *f = buildFilter(*it);
			f->setProperty("first", first);
			first = false;
			cl->addWidget(f);
		}
		list->addWidget(card);
	}
	list->addStretch(1);

	QWidget *old = scroll->takeWidget();
	scroll->setWidget(host);
	if (old)
		old->deleteLater();
	scroll->verticalScrollBar()->setValue(scrollPos);
}

QString ShaderDock::labelOf(const FilterItem &it)
{
	return it.type == FilterType::Effect3D      ? T(it.second ? "Effect3D2" : "Effect3D")
	       : it.type == FilterType::BfxRotation ? T("BfxRotation")
	       : it.entry                           ? QString::fromStdString(it.entry->display_label())
						    : QString::fromStdString(it.filter_name);
}

QFrame *ShaderDock::buildFilter(FilterItem &it)
{
	const std::string key = it.key;
	auto *box = new QFrame();
	box->setObjectName("sdFilter");
	auto *v = new QVBoxLayout(box);
	v->setContentsMargins(10, 8, 10, 8);
	v->setSpacing(6);

	auto *top = new QHBoxLayout();
	top->setSpacing(8);
	auto *enable = new Switch();
	enable->setChecked(it.enabled);
	top->addWidget(enable, 0, Qt::AlignVCenter);

	QString label = labelOf(it);
	QString filterName = QString::fromStdString(it.filter_name);
	QString detail = it.detail.empty() ? T("InlineShader") : QString::fromStdString(it.detail);
	auto *names = new QVBoxLayout();
	names->setSpacing(0);
	auto *title = named(label, "sdName");
	title->setToolTip(filterName);
	auto *sub = named(filterName != label ? filterName + " · " + detail : detail, "sdDetail");
	for (QLabel *l : {title, sub}) {
		l->setMinimumWidth(10);
		l->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
	}
	names->addWidget(title);
	names->addWidget(sub);
	top->addLayout(names, 1);
	v->addLayout(top);

	Row row;
	row.box = box;
	row.enable = enable;
	connect(enable, &Switch::toggled, this, [this, key](bool on) {
		if (FilterItem *i = find(key))
			setEnabled(*i, on);
	});

	if (it.type == FilterType::Sequence) {
		auto *controls = new QHBoxLayout();
		controls->setSpacing(4);
		auto button = [&](Glyph g, const QString &tip) {
			auto *b = new QToolButton();
			b->setObjectName("sdCtl");
			b->setIcon(glyph_icon(g, colors.text));
			b->setIconSize(QSize(16, 16));
			b->setFixedSize(28, 28);
			b->setToolTip(tip);
			b->setCursor(Qt::PointingHandCursor);
			controls->addWidget(b);
			return b;
		};
		auto *bStart = button(Glyph::Start, T("ToStart"));
		auto *bPlay = button(Glyph::Play, T("Play").arg(fmt(it.duration)));
		auto *bEnd = button(Glyph::End, T("ToEnd"));
		auto *slider = new QSlider(Qt::Horizontal);
		slider->setObjectName("sdProgress");
		slider->setRange(0, 1000);
		slider->setValue((int)std::lround(it.progress * 10.0));
		slider->setToolTip(T("ProgressOf").arg(filterName));
		slider->setMinimumWidth(40);
		controls->addSpacing(4);
		controls->addWidget(slider, 1);
		auto *pct = named(QString("%1%").arg(std::lround(it.progress)), "sdPct");
		pct->setMinimumWidth(pct->fontMetrics().horizontalAdvance("100%") + 4);
		pct->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
		controls->addWidget(pct);
		auto *loop = new QCheckBox(T("Loop"));
		loop->setObjectName("sdLoop");
		loop->setToolTip(T("LoopTip"));
		loop->setChecked(it.auto_play);
		controls->addWidget(loop);
		v->addLayout(controls);

		row.play = bPlay;
		row.slider = slider;
		row.pct = pct;
		row.loop = loop;

		connect(bStart, &QToolButton::clicked, this, [this, key] {
			if (FilterItem *i = find(key))
				jump(*i, 0.0);
		});
		connect(bEnd, &QToolButton::clicked, this, [this, key] {
			if (FilterItem *i = find(key))
				jump(*i, 100.0);
		});
		connect(bPlay, &QToolButton::clicked, this, [this, key] {
			FilterItem *i = find(key);
			if (!anims.count(key)) {
				if (i)
					play(*i);
			} else if (i) {
				stopPlaying(*i);
			}
		});
		// Solo los cambios del usuario: los del dock se hacen con las señales bloqueadas
		connect(slider, &QSlider::valueChanged, this, [this, key](int value) {
			if (FilterItem *i = find(key))
				jump(*i, value / 10.0);
		});
		connect(loop, &QCheckBox::toggled, this, [this, key](bool on) {
			if (FilterItem *i = find(key))
				setLoop(*i, on);
		});
	}

	if (it.has_power || !it.presets.empty()) {
		auto *controls = new QHBoxLayout();
		controls->setSpacing(6);
		if (it.has_power) {
			auto *b = new QToolButton();
			b->setObjectName("sdState");
			b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
			b->setIconSize(QSize(13, 13));
			b->setCursor(Qt::PointingHandCursor);
			b->setToolTip(T("PowerTip"));
			// Tan alto como el menú: llena el renglón, con el margen que los temas de OBS dan a los menús
			b->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
			b->setProperty("power", true);
			// Ancho del texto más largo, para que el menú no se mueva al encender y apagar
			QFont f = font();
			f.setPixelSize(11);
			f.setWeight(QFont::DemiBold);
			const QFontMetrics fm(f);
			b->setMinimumWidth(
				std::max(fm.horizontalAdvance(T("PowerOn")), fm.horizontalAdvance(T("PowerOff"))) + 40);
			controls->addWidget(b);
			row.power = b;
			connect(b, &QToolButton::clicked, this, [this, key] {
				if (FilterItem *i = find(key)) {
					set_power(*i, !i->power);
					showRow(*i);
				}
			});
		}
		if (!it.presets.empty()) {
			auto *list = new PresetCombo();
			list->setPlaceholderText(T("PresetNone"));
			list->setToolTip(T("PresetTip"));
			list->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
			list->setMinimumContentsLength(6);
			for (const auto &name : it.presets)
				list->addItem(QString::fromStdString(name));
			controls->addWidget(list, 1);
			row.preset = list;
			// activated y no currentIndexChanged: elegir el mismo lo vuelve a aplicar
			connect(list, &QComboBox::activated, this, [this, key](int index) {
				FilterItem *i = find(key);
				if (i && index >= 0 && index < (int)i->presets.size())
					apply_preset(*i, i->presets[index]);
			});
		} else {
			controls->addStretch(1);
		}
		v->addLayout(controls);
	}

	if (it.type == FilterType::Notch) {
		// Estados: un botón por estado (el actual resaltado)
		auto *grid = new QGridLayout();
		grid->setSpacing(4);
		for (int i = 0; i < notch::COUNT; i++) {
			auto *b = new QToolButton();
			b->setObjectName("sdState");
			b->setText(T(notch::LOCALE[i]));
			b->setToolTip(T("NotchStateTip")
					      .arg(notch::CONTENT_PREFIX + QString(notch::NAMES[i]))
					      .arg(notch::HOTKEYS[i]));
			b->setCursor(Qt::PointingHandCursor);
			b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
			grid->addWidget(b, i / 3, i % 3);
			row.states[i] = b;
			connect(b, &QToolButton::clicked, this, [this, key, i] { notchGo(key, i); });
		}
		v->addLayout(grid);

		// Estilo, escala y alto de la barra: se guardan en el filtro
		auto n = notches.find(key);
		const notch::Config cfg = n != notches.end() ? n->second.config() : notch::Config::read(it.filter);
		auto *opts = new QHBoxLayout();
		opts->setSpacing(6);
		auto *style = new QComboBox();
		style->addItem(T("NotchStyleNotch"));
		style->addItem(T("NotchStyleIsland"));
		style->addItem(T("NotchStyleIphone"));
		style->setCurrentIndex(cfg.style);
		auto *scale = new QDoubleSpinBox();
		scale->setRange(0.5, 4.0);
		scale->setSingleStep(0.05);
		scale->setDecimals(2);
		scale->setValue(cfg.scale);
		scale->setToolTip(T("NotchScaleTip"));
		auto *bar = new QDoubleSpinBox();
		bar->setRange(16.0, 60.0);
		bar->setSingleStep(0.5);
		bar->setDecimals(1);
		bar->setValue(cfg.bar);
		bar->setToolTip(T("NotchBarTip"));
		opts->addWidget(style, 1);
		opts->addWidget(named(T("NotchScale"), "sdNotchLbl"));
		opts->addWidget(scale);
		opts->addWidget(named(T("NotchBar"), "sdNotchLbl"));
		opts->addWidget(bar);
		v->addLayout(opts);
		// Para comparar: resortes con el QTimer del dock (como siempre) o un paso por cuadro de OBS
		auto *obsClock = new QCheckBox(T("NotchObsClock"));
		obsClock->setToolTip(T("NotchObsClockTip"));
		obsClock->setChecked(cfg.obsClock);
		v->addWidget(obsClock);
		row.notchStyle = style;
		row.notchScale = scale;
		row.notchBar = bar;
		row.notchClock = obsClock;

		auto change = [this, key, style, scale, bar, obsClock] {
			auto d = notches.find(key);
			FilterItem *i = find(key);
			if (d == notches.end() || !i)
				return;
			notch::Config c = d->second.config();
			c.style = style->currentIndex();
			c.scale = scale->value();
			c.bar = bar->value();
			c.obsClock = obsClock->isChecked();
			c.write(i->filter);
			d->second.setConfig(c);
			startTimer();
		};
		connect(style, QOverload<int>::of(&QComboBox::currentIndexChanged), this, change);
		connect(scale, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, change);
		connect(bar, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, change);
		connect(obsClock, &QCheckBox::toggled, this, change);
	}

	if (it.type == FilterType::Effect3D || it.type == FilterType::BfxRotation) {
		auto kind = it.type == FilterType::Effect3D ? RotationPad::Kind::Effect3D : RotationPad::Kind::Bfx;
		row.pad = new RotationPad(kind, it.source, it.filter);
		v->addWidget(row.pad);
	} else if (it.type == FilterType::Corners) {
		row.pad = new CornerPad(it.source, it.filter);
		v->addWidget(row.pad);
	}

	rows[key] = row;
	showRow(it);
	showNotch(key);
	if (anims.count(key))
		setPlaying(key, true);
	return box;
}

void ShaderDock::showRow(const FilterItem &it)
{
	auto r = rows.find(it.key);
	if (r == rows.end())
		return;
	Row &row = r->second;
	if (row.enable) {
		QSignalBlocker b(row.enable);
		row.enable->setChecked(it.enabled);
		row.enable->setToolTip(it.enabled ? T("TurnOff") : T("TurnOn"));
	}
	// Apagado: los nombres atenuados (los controles siguen activos para dejarlo preparado)
	if (row.box && row.box->property("off").toBool() == it.enabled) {
		row.box->setProperty("off", !it.enabled);
		repolish(row.box);
	}
	if (row.slider && !row.slider->isSliderDown()) {
		QSignalBlocker b(row.slider);
		row.slider->setValue((int)std::lround(it.progress * 10.0));
	}
	if (row.pct)
		row.pct->setText(QString("%1%").arg(std::lround(it.progress)));
	if (row.loop) {
		QSignalBlocker b(row.loop);
		row.loop->setChecked(it.auto_play);
	}
	if (row.play && !anims.count(it.key))
		row.play->setToolTip(T("Play").arg(fmt(it.duration)));
	if (row.power) {
		// Como los botones de OBS: el texto dice lo que hará, y encendido se resalta
		row.power->setText(T(it.power ? "PowerOff" : "PowerOn"));
		row.power->setIcon(glyph_icon(Glyph::Power, it.power ? QColor(Qt::white) : colors.text));
		if (row.power->property("playing").toBool() != it.power) {
			row.power->setProperty("playing", it.power);
			repolish(row.power);
		}
	}
	if (row.preset) {
		QSignalBlocker b(row.preset);
		auto p = std::find(it.presets.begin(), it.presets.end(), it.preset);
		row.preset->setCurrentIndex(p == it.presets.end() ? -1 : (int)(p - it.presets.begin()));
	}
}

void ShaderDock::setPlaying(const std::string &key, bool playing)
{
	auto r = rows.find(key);
	if (r == rows.end() || !r->second.play)
		return;
	QToolButton *b = r->second.play;
	b->setIcon(playing ? glyph_icon(Glyph::Stop, Qt::white) : glyph_icon(Glyph::Play, colors.text));
	if (b->property("playing").toBool() != playing) {
		b->setProperty("playing", playing);
		repolish(b);
	}
	FilterItem *it = find(key);
	b->setToolTip(playing ? T("Stop") : T("Play").arg(fmt(it ? it->duration : 0.0)));
}

/* ------------------------------------------------------------------ acciones */

void ShaderDock::setEnabled(FilterItem &it, bool on)
{
	it.enabled = on;
	if (it.is_source)
		show_source(it.source, on);
	else
		obs_source_set_enabled(it.filter, on);
	showRow(it);
}

// Inicia la secuencia: apaga el bucle y mueve Progreso de 0 a 100 en la duración del filtro. Los packs que
// la corren solos nada más se disparan
void ShaderDock::play(FilterItem &it)
{
	startAnim(it); // también detiene la que estuviera corriendo
	if (it.self_run) {
		trigger(it);
		return;
	}
	set_progress(it, 0.0, 0);
	Run r;
	r.filter = OBSGetWeakRef(it.filter);
	r.duration = it.duration > 0.0 ? it.duration : 8.0;
	std::lock_guard<std::mutex> lock(runsMutex);
	runs[it.key] = r;
}

// Hilo de video, antes de que OBS mueva las fuentes: el cambio se ve en este mismo cuadro. El candado se
// queda puesto al escribir para que, tras stopRun, ya no llegue ningún Progreso atrasado
void ShaderDock::stepRuns(double seconds)
{
	std::lock_guard<std::mutex> lock(runsMutex);
	for (auto r = runs.begin(); r != runs.end();) {
		OBSSourceAutoRelease filter = obs_weak_source_get_source(r->second.filter);
		r->second.seconds += seconds;
		const double p = std::min(100.0, r->second.seconds / r->second.duration * 100.0);
		if (filter) {
			OBSDataAutoRelease d = obs_data_create();
			obs_data_set_double(d, "progress", p);
			obs_source_update(filter, d);
		}
		r = !filter || p >= 100.0 ? runs.erase(r) : std::next(r);
	}
}

void ShaderDock::stopRun(const std::string &key)
{
	std::lock_guard<std::mutex> lock(runsMutex);
	runs.erase(key);
}

void ShaderDock::startAnim(FilterItem &it)
{
	stop(it.key);
	Anim a;
	a.clock.start();
	a.duration = it.duration > 0.0 ? it.duration : 8.0;
	anims[it.key] = a;
	it.auto_play = false;
	it.progress = 0.0;
	showRow(it);
	setPlaying(it.key, true);
	startTimer();
}

void ShaderDock::animate()
{
	for (auto a = anims.begin(); a != anims.end();) {
		FilterItem *it = find(a->first);
		if (!it) {
			a = anims.erase(a);
			continue;
		}
		double p = std::min(100.0, a->second.clock.elapsed() / (a->second.duration * 10.0));
		it->progress = p;
		showRow(*it);
		if (p >= 100.0) {
			std::string key = a->first;
			a = anims.erase(a);
			setPlaying(key, false);
		} else {
			++a;
		}
	}

	// Notch: resortes y estados temporales (HUD y Aviso regresan solos)
	const double t = now();
	const double dt = t - lastTick;
	lastTick = t;
	bool notchBusy = false;
	for (auto &[key, drv] : notches) {
		// Los de reloj de OBS los avanza obsStep, un paso por cuadro
		if (!drv.active() || drv.config().obsClock)
			continue;
		FilterItem *it = find(key);
		if (!it)
			continue;
		const notch::State before = drv.state();
		drv.tick(it->filter, it->source, t, dt);
		if (drv.state() != before)
			showNotch(key);
		notchBusy |= drv.active();
	}

	if (anims.empty() && !notchBusy)
		animTimer.stop();
}

void ShaderDock::startTimer()
{
	wakeObsClock();
	if (animTimer.isActive())
		return;
	lastTick = now();
	animTimer.start();
}

/* ------------------------------------------------------------------ reloj de OBS */

// Hilo de video: una vez por cuadro. Mueve las secuencias; para el notch solo suma y, si no hay un paso en
// camino, pide uno.
void ShaderDock::onObsTick(void *data, float seconds)
{
	auto *d = static_cast<ShaderDock *>(data);
	d->stepRuns(seconds);
	if (!d->obsWanted.load(std::memory_order_relaxed))
		return;
	d->obsPendingNs.fetch_add((int64_t)((double)seconds * 1e9), std::memory_order_relaxed);
	if (d->obsStepQueued.exchange(true))
		return;
	QMetaObject::invokeMethod(d, [d] { d->obsStep(); }, Qt::QueuedConnection);
}

// Hilo de Qt: aplica los segundos de OBS acumulados (normalmente uno o dos cuadros)
void ShaderDock::obsStep()
{
	obsStepQueued.store(false);
	const double dt = (double)obsPendingNs.exchange(0) / 1e9;
	if (!alive)
		return;
	const double t = now();
	bool busy = false;
	for (auto &[key, drv] : notches) {
		if (!drv.config().obsClock || !drv.active())
			continue;
		FilterItem *it = find(key);
		if (!it)
			continue;
		const notch::State before = drv.state();
		drv.tick(it->filter, it->source, t, dt);
		if (drv.state() != before)
			showNotch(key);
		busy |= drv.active();
	}
	if (!busy)
		obsWanted.store(false);
}

// Hay algo que mover con reloj de OBS: el tick empieza a contar desde aquí
void ShaderDock::wakeObsClock()
{
	bool any = false;
	for (auto &[key, drv] : notches)
		any |= drv.config().obsClock && drv.active();
	if (any && !obsWanted.load()) {
		obsPendingNs.store(0);
		obsWanted.store(true);
	}
}

/* ------------------------------------------------------------------ notch */

// Un conductor por filtro de notch; los que ya existían siguen en su estado tras refrescar
void ShaderDock::syncNotches()
{
	for (auto n = notches.begin(); n != notches.end();) {
		FilterItem *it = find(n->first);
		n = it && it->type == FilterType::Notch ? std::next(n) : notches.erase(n);
	}
	for (auto &it : cat.items)
		if (it.type == FilterType::Notch && !notches.count(it.key))
			notches[it.key].init(it.filter, it.source, notch::Config::read(it.filter));
}

void ShaderDock::notchGo(const std::string &key, int which)
{
	auto n = notches.find(key);
	if (n == notches.end())
		return;
	if (which >= notch::COUNT)
		n->second.toggleOpen(now());
	else
		n->second.go((notch::State)which, now());
	showNotch(key);
	startTimer();
}

// Los atajos mueven todos los notch de la colección (normalmente hay uno)
void ShaderDock::notchAll(int which)
{
	std::vector<std::string> keys;
	for (const auto &n : notches)
		keys.push_back(n.first);
	for (const auto &k : keys)
		notchGo(k, which);
}

void ShaderDock::showNotch(const std::string &key)
{
	auto r = rows.find(key);
	auto n = notches.find(key);
	if (r == rows.end() || n == notches.end())
		return;
	for (int i = 0; i < notch::COUNT; i++) {
		QToolButton *b = r->second.states[i];
		if (!b)
			continue;
		const bool on = n->second.state() == i;
		if (b->property("playing").toBool() != on) {
			b->setProperty("playing", on);
			repolish(b);
		}
	}
}

// Mismos nombres que tenía notch.lua: StreamerBot y otros clientes del WebSocket siguen usando
// TriggerHotkeyByName con notch_aviso, notch_toggle…
void ShaderDock::registerHotkeys()
{
	for (int i = 0; i <= notch::COUNT; i++) {
		QString what = i < notch::COUNT ? T(notch::LOCALE[i]) : T("NotchToggle");
		QByteArray desc = T("NotchHotkey").arg(what).toUtf8();
		hotkeys[i] = obs_hotkey_register_frontend(hotkey_name(i), desc.constData(), onHotkey, this);
	}
}

void ShaderDock::onHotkey(void *data, obs_hotkey_id id, obs_hotkey_t *, bool pressed)
{
	if (!pressed)
		return;
	auto *d = static_cast<ShaderDock *>(data);
	// Llega en el hilo de atajos: se pasa al de Qt
	QMetaObject::invokeMethod(
		d,
		[d, id] {
			if (!d->alive)
				return;
			for (int i = 0; i <= notch::COUNT; i++)
				if (d->hotkeys[i] == id)
					d->notchAll(i);
		},
		Qt::QueuedConnection);
}

void ShaderDock::stop(const std::string &key)
{
	stopRun(key);
	if (anims.erase(key))
		setPlaying(key, false);
}

// Detiene la secuencia donde va
void ShaderDock::stopPlaying(FilterItem &it)
{
	if (it.self_run)
		jump(it, it.progress); // el pack seguiría solo
	else
		stop(it.key);
}

void ShaderDock::stopAll()
{
	std::vector<std::string> keys;
	for (auto &a : anims)
		keys.push_back(a.first);
	for (auto &k : keys)
		stop(k);
}

void ShaderDock::jump(FilterItem &it, double p)
{
	stop(it.key);
	it.auto_play = false;
	it.progress = p;
	set_progress(it, p, 0);
	showRow(it);
}

void ShaderDock::setLoop(FilterItem &it, bool on)
{
	if (on)
		stop(it.key);
	it.auto_play = on;
	set_progress(it, -1.0, on ? 1 : 0);
	showRow(it);
}

/* ------------------------------------------------------------------ preferencias */

void ShaderDock::loadConfig()
{
	char *path = obs_module_config_path("dock.json");
	OBSDataAutoRelease d = path ? obs_data_create_from_json_file(path) : nullptr;
	bfree(path);
	if (!d)
		return;
	QSignalBlocker b1(tabFx), b2(showOthers), b3(liveOnly), b4(tabGeo);
	(obs_data_get_int(d, "tab") == 1 ? tabGeo : tabFx)->setChecked(true);
	showOthers->setChecked(obs_data_get_bool(d, "show_others"));
	liveOnly->setChecked(obs_data_get_bool(d, "live_only"));

	// Teclas asignadas a los atajos del notch (OBS no guarda las de un dock)
	OBSDataAutoRelease hk = obs_data_get_obj(d, "hotkeys");
	if (hk)
		for (int i = 0; i <= notch::COUNT; i++) {
			OBSDataArrayAutoRelease a = obs_data_get_array(hk, hotkey_name(i));
			if (a)
				obs_hotkey_load(hotkeys[i], a);
		}
}

void ShaderDock::saveConfig()
{
	char *dir = obs_module_config_path("");
	char *path = obs_module_config_path("dock.json");
	if (dir && path) {
		os_mkdirs(dir);
		OBSDataAutoRelease d = obs_data_create();
		obs_data_set_int(d, "tab", geoTab() ? 1 : 0);
		obs_data_set_bool(d, "show_others", showOthers->isChecked());
		obs_data_set_bool(d, "live_only", liveOnly->isChecked());
		OBSDataAutoRelease hk = obs_data_create();
		for (int i = 0; i <= notch::COUNT; i++) {
			OBSDataArrayAutoRelease a = obs_hotkey_save(hotkeys[i]);
			obs_data_set_array(hk, hotkey_name(i), a);
		}
		obs_data_set_obj(d, "hotkeys", hk);
		obs_data_save_json_safe(d, path, "tmp", "bak");
	}
	bfree(dir);
	bfree(path);
}
