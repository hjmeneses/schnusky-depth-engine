/*
 * Filtro "Profundidad automática" (Depth Contract v1, Hito 2).
 *
 * Va en una fuente de imagen. Cuando cambia la foto, un hilo de trabajo consigue su mapa de
 * profundidad, en este orden (§8):
 *   1. <foto>.depth.png junto a la foto (el mapa manual siempre gana)
 *   2. la caché: <config>/schnusky-depth/v1/<clave>.depth.png
 *   3. el modelo (Depth Anything V2 Small por ONNX Runtime), que además lo guarda en la caché
 * y el filtro escribe depth_map y depth_size en los filtros de shader de la misma fuente que usan el
 * contrato. El hilo de trabajo no toca fuentes de OBS: deja el resultado y el filtro lo aplica en su
 * propio tick.
 */

#include "depth-engine.hpp"
#include "depth-model.hpp"
#include "depth-png.h"
#include "model-download.hpp"
#include "sha256.h"

#include <obs-module.h>
#include <plugin-support.h>
#include <graphics/graphics.h>
#include <util/dstr.h>
#include <util/platform.h>
#include <util/threading.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <ctime>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

constexpr int kContractVersion = 1;
constexpr const char *kModelId = "depth-anything-v2-small";
constexpr const char *kModelLicense = "Apache-2.0";
constexpr int kInputSize = 518;
constexpr bool kRefinedEdges = false;

// ---- Estado compartido entre el filtro y el hilo de trabajo ------------------------------------

struct State {
	std::mutex m;
	bool dead = false;
	std::string file; // foto que se está siguiendo
	uint64_t generation = 0;
	bool busy = false;
	std::string map; // mapa listo para `file` (vacío si no hay)
	uint32_t map_w = 0, map_h = 0;
	std::string status;
	std::string model_path; // ajustes del filtro, escritos por update() desde la interfaz
	int max_side = 1024;
};

struct Job {
	std::shared_ptr<State> st;
	uint64_t generation;
	std::string file;
	std::string model_path;
	int max_side;
	bool force;
	bool download = false; // bajar el modelo antes de calcular
};

std::string text(const char *key)
{
	return obs_module_text(key);
}

std::string fmt(const char *key, const std::string &a)
{
	struct dstr s = {0};
	dstr_copy(&s, obs_module_text(key));
	dstr_replace(&s, "%1", a.c_str());
	std::string r = s.array ? s.array : "";
	dstr_free(&s);
	return r;
}

std::string stem_depth_path(const std::string &file)
{
	size_t slash = file.find_last_of("/\\");
	size_t dot = file.find_last_of('.');
	std::string base =
		(dot != std::string::npos && (slash == std::string::npos || dot > slash)) ? file.substr(0, dot) : file;
	return base + ".depth.png";
}

std::string cache_dir()
{
	char *p = obs_module_config_path("schnusky-depth/v1");
	std::string s = p ? p : "";
	bfree(p);
	std::replace(s.begin(), s.end(), '\\', '/'); // el contrato usa "/" en depth_map
	return s;
}

std::string default_model_path()
{
	char *p = obs_module_config_path("models/depth-anything-v2-small.onnx");
	std::string s = p ? p : "";
	bfree(p);
	return s;
}

// ---- Hilo de trabajo ----------------------------------------------------------------------------

class Worker {
public:
	static Worker &get()
	{
		static Worker w;
		return w;
	}

	void start()
	{
		if (!thread.joinable())
			thread = std::thread([this] { loop(); });
	}

	void stop()
	{
		{
			std::lock_guard<std::mutex> l(m);
			quit = true;
		}
		quitting = true;
		cv.notify_all();
		if (thread.joinable())
			thread.join();
	}

	void push(Job job)
	{
		{
			std::lock_guard<std::mutex> l(m);
			// Un solo trabajo pendiente por filtro: el último gana
			queue.erase(std::remove_if(queue.begin(), queue.end(),
						   [&](const Job &j) { return j.st == job.st; }),
				    queue.end());
			queue.push_back(std::move(job));
		}
		cv.notify_one();
	}

private:
	void loop()
	{
		os_set_thread_name("schnusky-depth-worker");
		for (;;) {
			Job job;
			{
				std::unique_lock<std::mutex> l(m);
				cv.wait(l, [&] { return quit || !queue.empty(); });
				if (quit)
					return;
				job = std::move(queue.front());
				queue.pop_front();
			}
			process(job);
		}
	}

	static void finish(const Job &job, const std::string &map, uint32_t w, uint32_t h, const std::string &status)
	{
		std::lock_guard<std::mutex> l(job.st->m);
		if (job.st->dead || job.st->generation != job.generation)
			return; // el filtro ya no existe o la foto cambió mientras tanto
		job.st->busy = false;
		job.st->map = map;
		job.st->map_w = w;
		job.st->map_h = h;
		job.st->status = status;
	}

	static void progress(const Job &job, const std::string &status)
	{
		std::lock_guard<std::mutex> l(job.st->m);
		if (job.st->generation == job.generation)
			job.st->status = status;
	}

	static bool download(const Job &job, std::string &err)
	{
		progress(job, fmt("Status.Downloading", "0 %"));
		auto cb = [&job](double f) {
			if (Worker::get().quitting)
				return false;
			{
				std::lock_guard<std::mutex> l(job.st->m);
				if (job.st->dead)
					return false;
			}
			if (f >= 0.0)
				progress(job, fmt("Status.Downloading", std::to_string((int)(f * 100.0)) + " %"));
			return true;
		};
		return depth::download_model(job.model_path, cb, err);
	}

	static void process(const Job &job)
	{
		if (job.download && !os_file_exists(job.model_path.c_str())) {
			std::string err;
			if (!download(job, err)) {
				finish(job, "", 0, 0, fmt("Status.Error", err));
				return;
			}
		}
		if (job.file.empty() || !os_file_exists(job.file.c_str())) {
			finish(job, "", 0, 0, text("Status.NoImage"));
			return;
		}

		// 1. Mapa manual junto a la foto
		std::string manual = stem_depth_path(job.file);
		uint32_t w = 0, h = 0;
		if (os_file_exists(manual.c_str()) && depth_png_size(manual.c_str(), &w, &h)) {
			finish(job, manual, w, h, fmt("Status.Manual", std::to_string(w) + "×" + std::to_string(h)));
			return;
		}

		std::string err, model_sha;
		bool is_default = job.model_path == default_model_path();

		// 2. Caché, con la clave de §8. Sin el modelo por defecto se usa su SHA-256 conocido: los mapas
		// ya calculados siguen sirviendo aunque falte el archivo.
		bool have_model = os_file_exists(job.model_path.c_str());
		if (!have_model && is_default) {
			model_sha = depth::kModelSha256;
		} else if (!depth::Model::get().hash(job.model_path, model_sha, err)) {
			finish(job, "", 0, 0, fmt("Status.Error", err));
			return;
		}
		char src_sha[65];
		if (!sha256_file_hex(job.file.c_str(), src_sha)) {
			finish(job, "", 0, 0, fmt("Status.Error", text("Error.ReadImage")));
			return;
		}
		std::string key_text = std::string("schnusky-depth\n") + std::to_string(kContractVersion) + "\n" +
				       src_sha + "\n" + kModelId + "\n" + model_sha + "\n" +
				       std::to_string(kInputSize) + "\n" + (kRefinedEdges ? "true" : "false") + "\n" +
				       std::to_string(job.max_side);
		struct sha256_ctx c;
		sha256_init(&c);
		sha256_update(&c, key_text.data(), key_text.size());
		char key[65];
		sha256_final_hex(&c, key);
		std::string dir = cache_dir();
		std::string png = dir + "/" + key + ".depth.png";
		std::string json = dir + "/" + key + ".json";
		if (!job.force && os_file_exists(png.c_str()) && depth_png_size(png.c_str(), &w, &h)) {
			finish(job, png, w, h, fmt("Status.Cached", std::to_string(w) + "×" + std::to_string(h)));
			return;
		}

		// 3. El modelo: la sesión de ONNX Runtime se carga solo aquí, cuando hace falta calcular
		if (!have_model) {
			finish(job, "", 0, 0,
			       is_default ? text("Status.NeedModel")
					  : fmt("Status.Error", fmt("Error.NoModel", job.model_path)));
			return;
		}
		progress(job, text("Status.LoadingModel"));
		if (!depth::Model::get().ensure(job.model_path, err)) {
			finish(job, "", 0, 0, fmt("Status.Error", err));
			return;
		}
		progress(job, text("Status.Computing"));
		uint64_t t0 = os_gettime_ns();
		// Solo decodifica a memoria (sin textura ni contexto gráfico)
		enum gs_color_format format = GS_UNKNOWN;
		uint32_t pw = 0, ph = 0;
		uint8_t *pixels =
			gs_create_texture_file_data2(job.file.c_str(), GS_IMAGE_ALPHA_STRAIGHT, &format, &pw, &ph);
		bool bgra = format == GS_BGRA || format == GS_BGRX;
		if (!pixels || !pw || !ph || !(bgra || format == GS_RGBA)) {
			bfree(pixels);
			finish(job, "", 0, 0, fmt("Status.Error", text("Error.DecodeImage")));
			return;
		}
		std::vector<uint8_t> rgba((size_t)pw * ph * 4);
		for (size_t i = 0; i < (size_t)pw * ph; i++) {
			const uint8_t *s = pixels + i * 4;
			uint8_t *d = &rgba[i * 4];
			d[0] = bgra ? s[2] : s[0];
			d[1] = s[1];
			d[2] = bgra ? s[0] : s[2];
			d[3] = 255;
		}
		bfree(pixels);

		std::vector<float> disp;
		uint32_t ow = 0, oh = 0;
		if (!depth::Model::get().run(rgba.data(), pw, ph, kInputSize, disp, ow, oh, err)) {
			finish(job, "", 0, 0, fmt("Status.Error", err));
			return;
		}
		rgba.clear();
		rgba.shrink_to_fit();

		// Disparidad relativa → 0..1, 1 = cerca (§3)
		auto mm = std::minmax_element(disp.begin(), disp.end());
		float lo = *mm.first, span = std::max(*mm.second - *mm.first, 1e-12f);
		for (float &v : disp)
			v = (v - lo) / span;

		// Aspecto exacto de la foto (§3), lado mayor = max_side como mucho
		uint32_t side = std::min<uint32_t>((uint32_t)job.max_side, std::max(pw, ph));
		if (pw >= ph) {
			w = side;
			h = std::max<uint32_t>(1, (uint32_t)std::lround((double)side * ph / pw));
		} else {
			h = side;
			w = std::max<uint32_t>(1, (uint32_t)std::lround((double)side * pw / ph));
		}
		std::vector<float> map((size_t)w * h);
		depth::resample(disp.data(), ow, oh, map.data(), w, h);

		os_mkdirs(dir.c_str());
		if (!depth_png_write(png.c_str(), map.data(), w, h)) {
			finish(job, "", 0, 0, fmt("Status.Error", text("Error.WriteCache")));
			return;
		}
		char when[32];
		time_t now = time(nullptr);
		struct tm tmv;
#ifdef _WIN32
		gmtime_s(&tmv, &now);
#else
		gmtime_r(&now, &tmv);
#endif
		strftime(when, sizeof(when), "%Y-%m-%dT%H:%M:%SZ", &tmv);
		struct dstr js = {0};
		dstr_printf(
			&js,
			"{\n  \"contract_version\": %d,\n  \"source_sha256\": \"%s\",\n  \"source_size\": [%u, %u],\n"
			"  \"depth_size\": [%u, %u],\n  \"depth_max_side\": %d,\n  \"model_id\": \"%s\",\n"
			"  \"model_sha256\": \"%s\",\n  \"model_license\": \"%s\",\n  \"input_size\": %d,\n"
			"  \"encoding\": \"rg16-packed\",\n  \"near\": 1.0,\n  \"refined_edges\": %s,\n"
			"  \"created_utc\": \"%s\",\n  \"producer\": \"schnusky-depth-engine %s\"\n}\n",
			kContractVersion, src_sha, pw, ph, w, h, job.max_side, kModelId, model_sha.c_str(),
			kModelLicense, kInputSize, kRefinedEdges ? "true" : "false", when, PLUGIN_VERSION);
		os_quick_write_utf8_file(json.c_str(), js.array, js.len, false);
		dstr_free(&js);

		double secs = (os_gettime_ns() - t0) / 1e9;
		obs_log(LOG_INFO, "mapa %ux%u para %s en %.1f s → %s", w, h, job.file.c_str(), secs, png.c_str());
		char t[32];
		snprintf(t, sizeof(t), "%.1f", secs);
		finish(job, png, w, h,
		       fmt("Status.Computed", std::to_string(w) + "×" + std::to_string(h) + ", " + t + " s"));
	}

	std::mutex m;
	std::condition_variable cv;
	std::deque<Job> queue;
	std::thread thread;
	bool quit = false;

public:
	std::atomic<bool> quitting{false}; // corta una descarga en curso al cerrar OBS
};

// ---- El filtro ----------------------------------------------------------------------------------

struct Filter {
	obs_source_t *self = nullptr;
	std::shared_ptr<State> st = std::make_shared<State>();
	float timer = 0.0f;
	std::string last_status;
};

// Un filtro que usa el contrato, con el prefijo de sus ajustes
struct Target {
	obs_source_t *src;
	std::string prefix; // "" en obs-shaderfilter, "<pack>." en Schnusky FX
	bool wants_size;    // obs-shaderfilter necesita depth_size; Schnusky FX lee el tamaño de la textura
};

bool contract_target(obs_source_t *f, Target &t)
{
	const char *id = obs_source_get_unversioned_id(f);
	bool shader = strcmp(id, "shader_filter") == 0;
	bool fx = strcmp(id, "schnusky_fx_filter") == 0;
	if (!shader && !fx)
		return false;
	obs_data_t *s = obs_source_get_settings(f);
	std::string prefix = fx ? std::string(obs_data_get_string(s, "pack")) + "." : "";
	// Los dos filtros guardan por defecto cada parámetro con valor inicial; estos dos son del contrato
	bool yes = obs_data_has_default_value(s, (prefix + "depth_gamma").c_str()) &&
		   obs_data_has_default_value(s, (prefix + "depth_edge_bias").c_str());
	obs_data_release(s);
	if (yes)
		t = Target{f, prefix, shader};
	return yes;
}

void collect(obs_source_t *, obs_source_t *child, void *param)
{
	auto *v = static_cast<std::vector<Target> *>(param);
	Target t;
	if (contract_target(child, t)) {
		t.src = obs_source_get_ref(child);
		v->push_back(t);
	}
}

// Pone el mapa en los filtros del contrato de la fuente; devuelve cuántos cambió
int apply(obs_source_t *parent, const std::string &map, uint32_t w, uint32_t h)
{
	std::vector<Target> targets;
	obs_source_enum_filters(parent, collect, &targets);
	int changed = 0;
	for (const Target &t : targets) {
		std::string km = t.prefix + "depth_map", kw = t.prefix + "depth_size_0", kh = t.prefix + "depth_size_1";
		obs_data_t *s = obs_source_get_settings(t.src);
		bool same = map == obs_data_get_string(s, km.c_str()) &&
			    (!t.wants_size || (obs_data_get_double(s, kw.c_str()) == (double)w &&
					       obs_data_get_double(s, kh.c_str()) == (double)h));
		obs_data_release(s);
		if (!same) {
			obs_data_t *u = obs_data_create();
			obs_data_set_string(u, km.c_str(), map.c_str());
			if (t.wants_size) {
				obs_data_set_double(u, kw.c_str(), (double)w);
				obs_data_set_double(u, kh.c_str(), (double)h);
			}
			obs_source_update(t.src, u);
			obs_data_release(u);
			changed++;
		}
		obs_source_release(t.src);
	}
	return changed;
}
void enqueue(Filter *f, const std::string &file, bool force, bool download = false)
{
	Job job;
	{
		std::lock_guard<std::mutex> l(f->st->m);
		f->st->file = file;
		f->st->busy = true;
		f->st->map.clear();
		f->st->status = text("Status.Queued");
		job = Job{f->st, ++f->st->generation, file, f->st->model_path, f->st->max_side, force, download};
	}
	Worker::get().push(std::move(job));
}

const char *get_name(void *)
{
	return obs_module_text("Filter.Name");
}

void update(void *data, obs_data_t *settings)
{
	auto *f = static_cast<Filter *>(data);
	std::string model = obs_data_get_string(settings, "model_path");
	int side = (int)obs_data_get_int(settings, "max_side");
	std::lock_guard<std::mutex> l(f->st->m);
	if (model != f->st->model_path || side != f->st->max_side) {
		f->st->model_path = model;
		f->st->max_side = side;
		f->st->file.clear(); // el próximo tick vuelve a pedir el mapa
	}
}

void *create(obs_data_t *settings, obs_source_t *source)
{
	auto *f = new Filter;
	f->self = source;
	update(f, settings);
	return f;
}

void destroy(void *data)
{
	auto *f = static_cast<Filter *>(data);
	{
		std::lock_guard<std::mutex> l(f->st->m);
		f->st->dead = true;
	}
	delete f;
}

void defaults(obs_data_t *settings)
{
	obs_data_set_default_string(settings, "model_path", default_model_path().c_str());
	obs_data_set_default_int(settings, "max_side", 1024);
}

void tick(void *data, float seconds)
{
	auto *f = static_cast<Filter *>(data);
	f->timer += seconds;
	if (f->timer < 0.5f)
		return;
	f->timer = 0.0f;

	obs_source_t *parent = obs_filter_get_parent(f->self);
	if (!parent)
		return;
	obs_data_t *ps = obs_source_get_settings(parent);
	std::string file = obs_data_get_string(ps, "file");
	obs_data_release(ps);

	std::string map, status;
	uint32_t w = 0, h = 0;
	bool need = false;
	{
		std::lock_guard<std::mutex> l(f->st->m);
		need = file != f->st->file;
		map = f->st->map;
		w = f->st->map_w;
		h = f->st->map_h;
		status = f->st->status;
	}
	if (need) {
		enqueue(f, file, false);
		return;
	}
	// Se revisa en cada vuelta: así también reciben el mapa los shaders que se agregan después
	if (!map.empty()) {
		int n = apply(parent, map, w, h);
		if (n)
			obs_log(LOG_INFO, "'%s': mapa aplicado a %d filtro(s)", obs_source_get_name(parent), n);
	}
	if (status != f->last_status) {
		f->last_status = status;
		obs_log(LOG_INFO, "'%s': %s", obs_source_get_name(parent), status.c_str());
	}
}

void render(void *data, gs_effect_t *)
{
	obs_source_skip_video_filter(static_cast<Filter *>(data)->self);
}

bool recompute_clicked(obs_properties_t *, obs_property_t *, void *data)
{
	auto *f = static_cast<Filter *>(data);
	std::string file;
	{
		std::lock_guard<std::mutex> l(f->st->m);
		file = f->st->file;
	}
	if (!file.empty())
		enqueue(f, file, true);
	return false;
}

bool download_clicked(obs_properties_t *, obs_property_t *, void *data)
{
	auto *f = static_cast<Filter *>(data);
	// Siempre a la ruta por defecto: si el filtro apuntaba a otra, vuelve a la del modelo descargado
	std::string file;
	{
		std::lock_guard<std::mutex> l(f->st->m);
		file = f->st->file;
	}
	obs_source_t *parent = obs_filter_get_parent(f->self);
	if (file.empty() && parent) {
		obs_data_t *ps = obs_source_get_settings(parent);
		file = obs_data_get_string(ps, "file");
		obs_data_release(ps);
	}
	std::string def = default_model_path();
	obs_data_t *s = obs_source_get_settings(f->self);
	if (def != obs_data_get_string(s, "model_path")) {
		obs_data_set_string(s, "model_path", def.c_str());
		obs_source_update(f->self, nullptr);
	}
	obs_data_release(s);
	// enqueue deja st->file puesto: el tick no encola otro trabajo encima de la descarga
	enqueue(f, file, false, true);
	return false;
}

obs_properties_t *properties(void *data)
{
	auto *f = static_cast<Filter *>(data);
	obs_properties_t *props = obs_properties_create();
	std::string status;
	if (f) {
		std::lock_guard<std::mutex> l(f->st->m);
		status = f->st->status;
	}
	// La etiqueta es el estado: OBS muestra la etiqueta de un texto informativo
	std::string label = std::string(obs_module_text("Prop.Status")) + " " +
			    (status.empty() ? obs_module_text("Status.Waiting") : status);
	obs_properties_add_text(props, "status", label.c_str(), OBS_TEXT_INFO);
	obs_properties_add_text(props, "help", obs_module_text("Prop.Help"), OBS_TEXT_INFO);
	obs_properties_add_path(props, "model_path", obs_module_text("Prop.Model"), OBS_PATH_FILE, "ONNX (*.onnx)",
				nullptr);
	if (!os_file_exists(default_model_path().c_str()))
		obs_properties_add_button2(props, "download", obs_module_text("Prop.Download"), download_clicked, f);
	obs_properties_add_int(props, "max_side", obs_module_text("Prop.MaxSide"), 256, 4096, 64);
	obs_properties_add_button2(props, "recompute", obs_module_text("Prop.Recompute"), recompute_clicked, f);
	return props;
}

} // namespace

void depth_engine_register(void)
{
	Worker::get().start();
	struct obs_source_info info = {};
	info.id = "schnusky_depth_engine";
	info.type = OBS_SOURCE_TYPE_FILTER;
	info.output_flags = OBS_SOURCE_VIDEO;
	info.get_name = get_name;
	info.create = create;
	info.destroy = destroy;
	info.update = update;
	info.get_defaults = defaults;
	info.get_properties = properties;
	info.video_tick = tick;
	info.video_render = render;
	obs_register_source(&info);
}

void depth_engine_unregister(void)
{
	Worker::get().stop();
	depth::Model::get().shutdown();
}
