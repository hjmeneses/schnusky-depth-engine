#include "depth-model.hpp"
#include "sha256.h"

#include <obs-module.h>
#include <plugin-support.h>
#include <util/platform.h>

#include <onnxruntime_c_api.h>

#include <sys/stat.h>

#include <algorithm>
#include <cmath>
#include <thread>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace depth {

// ---- Reescalado -------------------------------------------------------------------------------

namespace {

struct Taps {
	std::vector<int> first;
	std::vector<int> count;
	std::vector<float> w; // count[i] pesos por salida, en bloques de `support`
	int support = 0;
};

// Pesos de un eje: filtro triangular de radio max(1, escala), centros de píxel alineados
Taps make_taps(uint32_t src, uint32_t dst)
{
	Taps t;
	double scale = (double)src / dst;
	double radius = std::max(1.0, scale);
	t.support = (int)std::ceil(radius) * 2 + 1;
	t.first.resize(dst);
	t.count.resize(dst);
	t.w.assign((size_t)dst * t.support, 0.0f);
	for (uint32_t i = 0; i < dst; i++) {
		double center = (i + 0.5) * scale - 0.5;
		int lo = std::max(0, (int)std::floor(center - radius + 1e-9) + 1);
		int hi = std::min((int)src - 1, (int)std::ceil(center + radius - 1e-9) - 1);
		if (hi < lo)
			lo = hi = std::clamp((int)std::lround(center), 0, (int)src - 1);
		double sum = 0.0;
		int n = std::min(hi - lo + 1, t.support);
		for (int k = 0; k < n; k++) {
			double wt = std::max(0.0, 1.0 - std::abs((lo + k) - center) / radius);
			t.w[(size_t)i * t.support + k] = (float)wt;
			sum += wt;
		}
		if (sum <= 0.0) {
			t.w[(size_t)i * t.support] = 1.0f;
			n = 1;
			sum = 1.0;
		}
		for (int k = 0; k < n; k++)
			t.w[(size_t)i * t.support + k] = (float)(t.w[(size_t)i * t.support + k] / sum);
		t.first[i] = lo;
		t.count[i] = n;
	}
	return t;
}

} // namespace

void resample(const float *src, uint32_t sw, uint32_t sh, float *dst, uint32_t dw, uint32_t dh)
{
	Taps tx = make_taps(sw, dw), ty = make_taps(sh, dh);
	std::vector<float> tmp((size_t)dw * sh);
	for (uint32_t y = 0; y < sh; y++) {
		const float *row = src + (size_t)y * sw;
		for (uint32_t x = 0; x < dw; x++) {
			const float *wt = &tx.w[(size_t)x * tx.support];
			float acc = 0.0f;
			for (int k = 0; k < tx.count[x]; k++)
				acc += row[tx.first[x] + k] * wt[k];
			tmp[(size_t)y * dw + x] = acc;
		}
	}
	for (uint32_t y = 0; y < dh; y++) {
		const float *wt = &ty.w[(size_t)y * ty.support];
		float *out = dst + (size_t)y * dw;
		std::fill(out, out + dw, 0.0f);
		for (int k = 0; k < ty.count[y]; k++) {
			const float *row = &tmp[(size_t)(ty.first[y] + k) * dw];
			for (uint32_t x = 0; x < dw; x++)
				out[x] += row[x] * wt[k];
		}
	}
}

// ---- ONNX Runtime -----------------------------------------------------------------------------

Model &Model::get()
{
	static Model m;
	return m;
}

static std::string tr(const char *key, const std::string &a = "")
{
	std::string s = obs_module_text(key);
	size_t at = s.find("%1");
	if (at != std::string::npos)
		s.replace(at, 2, a);
	return s;
}

#ifdef _WIN32
static std::wstring plugin_dir()
{
	HMODULE self = nullptr;
	GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
			   reinterpret_cast<LPCWSTR>(&plugin_dir), &self);
	wchar_t path[MAX_PATH * 2];
	DWORD n = GetModuleFileNameW(self, path, (DWORD)(sizeof(path) / sizeof(path[0])));
	std::wstring p(path, n);
	return p.substr(0, p.find_last_of(L"\\/") + 1);
}
#else
// Linux: <dir del .so>/schnusky-depth-engine/; macOS: Contents/Frameworks/ junto a Contents/MacOS/
static std::string runtime_path()
{
	Dl_info info = {};
	if (!dladdr(reinterpret_cast<void *>(&runtime_path), &info) || !info.dli_fname)
		return "";
	std::string p = info.dli_fname;
	p = p.substr(0, p.find_last_of('/') + 1);
#ifdef __APPLE__
	return p + "../Frameworks/libschnusky-onnxruntime.dylib";
#else
	return p + "schnusky-depth-engine/libschnusky-onnxruntime.so";
#endif
}
#endif

bool Model::load_library(std::string &err)
{
	if (api)
		return true;
	using GetApiBase = const OrtApiBase *(ORT_API_CALL *)(void);
	GetApiBase get_base = nullptr;
#ifdef _WIN32
	// Con nombre propio y ruta completa: otros plugins traen su onnxruntime.dll y Windows
	// reutilizaría la primera DLL cargada con el mismo nombre.
	std::wstring path = plugin_dir() + L"schnusky-onnxruntime.dll";
	HMODULE h = LoadLibraryExW(path.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
	if (!h) {
		err = tr("Error.NoRuntime", "schnusky-onnxruntime.dll");
		return false;
	}
	lib = h;
	get_base = reinterpret_cast<GetApiBase>(GetProcAddress(h, "OrtGetApiBase"));
#else
	// RTLD_LOCAL: sus símbolos no se mezclan con los de otro onnxruntime que ya esté en el proceso
	std::string path = runtime_path();
	void *h = path.empty() ? nullptr : dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
	if (!h) {
		const char *why = dlerror();
		obs_log(LOG_WARNING, "dlopen %s: %s", path.c_str(), why ? why : "?");
#if defined(__APPLE__) && defined(__x86_64__)
		err = tr("Error.IntelMac"); // ONNX Runtime publica macOS solo para Apple Silicon
#else
		err = tr("Error.NoRuntime", path);
#endif
		return false;
	}
	lib = h;
	get_base = reinterpret_cast<GetApiBase>(dlsym(h, "OrtGetApiBase"));
#endif
	if (!get_base) {
		err = tr("Error.BadRuntime", "OrtGetApiBase");
		return false;
	}
	const OrtApiBase *base = get_base();
	api = base->GetApi(ORT_API_VERSION);
	if (!api) {
		err = tr("Error.BadRuntime", std::string("ONNX Runtime ") + base->GetVersionString() + ", API " +
						     std::to_string(ORT_API_VERSION));
		return false;
	}
	ort_version = base->GetVersionString();
	return true;
}

#define ORT_CHECK(expr)                                         \
	do {                                                    \
		OrtStatus *st_ = (expr);                        \
		if (st_) {                                      \
			err = api->GetErrorMessage(st_);        \
			api->ReleaseStatus(st_);                \
			goto fail;                              \
		}                                               \
	} while (0)

bool Model::hash_locked(const std::string &path, std::string &out, std::string &err)
{
	struct stat st;
	if (os_stat(path.c_str(), &st) != 0) {
		err = tr("Error.NoModel", path);
		return false;
	}
	if (path == hash_path && (int64_t)st.st_size == hash_size && (int64_t)st.st_mtime == hash_mtime) {
		out = hash_value;
		return true;
	}
	char hex[65];
	if (!sha256_file_hex(path.c_str(), hex)) {
		err = tr("Error.ReadModel");
		return false;
	}
	hash_path = path;
	hash_size = (int64_t)st.st_size;
	hash_mtime = (int64_t)st.st_mtime;
	hash_value = out = hex;
	return true;
}

bool Model::hash(const std::string &path, std::string &out, std::string &err)
{
	std::lock_guard<std::mutex> lock(mtx);
	return hash_locked(path, out, err);
}

bool Model::ensure(const std::string &model_path, std::string &err)
{
	std::lock_guard<std::mutex> lock(mtx);
	if (session && model_path == loaded_path)
		return true;
	if (!load_library(err))
		return false;
	if (!os_file_exists(model_path.c_str())) {
		err = tr("Error.NoModel", model_path);
		return false;
	}
	if (session) {
		api->ReleaseSession(session);
		session = nullptr;
	}

	std::string hexs;
	if (!hash_locked(model_path, hexs, err))
		return false;
	const char *hex = hexs.c_str();

	OrtSessionOptions *so = nullptr;
	OrtAllocator *alloc = nullptr;
	char *name = nullptr;
	if (!env)
		ORT_CHECK(api->CreateEnv(ORT_LOGGING_LEVEL_WARNING, "schnusky-depth", &env));
	ORT_CHECK(api->CreateSessionOptions(&so));
	{
		// Pocos hilos: el mapa se calcula una vez por foto y OBS tiene que seguir fluido
		unsigned cores = std::max(1u, std::thread::hardware_concurrency());
		ORT_CHECK(api->SetIntraOpNumThreads(so, (int)std::clamp(cores / 2, 1u, 4u)));
		ORT_CHECK(api->SetSessionGraphOptimizationLevel(so, ORT_ENABLE_ALL));
	}
#ifdef _WIN32
	{
		wchar_t *wpath = nullptr;
		os_utf8_to_wcs_ptr(model_path.c_str(), 0, &wpath);
		OrtStatus *st = api->CreateSession(env, wpath, so, &session);
		bfree(wpath);
		ORT_CHECK(st);
	}
#else
	ORT_CHECK(api->CreateSession(env, model_path.c_str(), so, &session));
#endif
	ORT_CHECK(api->GetAllocatorWithDefaultOptions(&alloc));
	ORT_CHECK(api->SessionGetInputName(session, 0, alloc, &name));
	in_name = name;
	alloc->Free(alloc, name);
	name = nullptr;
	ORT_CHECK(api->SessionGetOutputName(session, 0, alloc, &name));
	out_name = name;
	alloc->Free(alloc, name);
	name = nullptr;
	api->ReleaseSessionOptions(so);

	loaded_path = model_path;
	model_sha = hex;
	obs_log(LOG_INFO, "modelo cargado: %s (ONNX Runtime %s, sha256 %.12s…)", model_path.c_str(),
		ort_version.c_str(), hex);
	return true;

fail:
	if (so)
		api->ReleaseSessionOptions(so);
	if (session) {
		api->ReleaseSession(session);
		session = nullptr;
	}
	loaded_path.clear();
	return false;
}

bool Model::run(const uint8_t *rgba, uint32_t w, uint32_t h, int input_size, std::vector<float> &out, uint32_t &ow,
		uint32_t &oh, std::string &err)
{
	std::lock_guard<std::mutex> lock(mtx);
	if (!session) {
		err = tr("Error.ModelNotLoaded");
		return false;
	}

	// Como el Resize oficial: el lado menor llega a input_size, ambos lados múltiplos de 14 hacia arriba
	double scale = std::max((double)input_size / w, (double)input_size / h);
	uint32_t nw = std::max(14u, (uint32_t)std::ceil(w * scale / 14.0) * 14);
	uint32_t nh = std::max(14u, (uint32_t)std::ceil(h * scale / 14.0) * 14);

	static const float mean[3] = {0.485f, 0.456f, 0.406f};
	static const float stdv[3] = {0.229f, 0.224f, 0.225f};
	std::vector<float> plane((size_t)w * h), input((size_t)3 * nw * nh);
	for (int c = 0; c < 3; c++) {
		for (size_t i = 0; i < plane.size(); i++)
			plane[i] = rgba[i * 4 + c] / 255.0f;
		float *dst = &input[(size_t)c * nw * nh];
		resample(plane.data(), w, h, dst, nw, nh);
		for (size_t i = 0; i < (size_t)nw * nh; i++)
			dst[i] = (dst[i] - mean[c]) / stdv[c];
	}

	OrtMemoryInfo *mi = nullptr;
	OrtValue *in = nullptr, *res = nullptr;
	OrtTensorTypeAndShapeInfo *info = nullptr;
	const int64_t shape[4] = {1, 3, (int64_t)nh, (int64_t)nw};
	const char *in_names[1] = {in_name.c_str()};
	const char *out_names[1] = {out_name.c_str()};
	float *data = nullptr;
	size_t dims = 0;
	int64_t d[4] = {0, 0, 0, 0};
	bool ok = false;

	ORT_CHECK(api->CreateCpuMemoryInfo(OrtArenaAllocator, OrtMemTypeDefault, &mi));
	ORT_CHECK(api->CreateTensorWithDataAsOrtValue(mi, input.data(), input.size() * sizeof(float), shape, 4,
						      ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, &in));
	ORT_CHECK(api->Run(session, nullptr, in_names, &in, 1, out_names, 1, &res));
	ORT_CHECK(api->GetTensorMutableData(res, reinterpret_cast<void **>(&data)));
	ORT_CHECK(api->GetTensorTypeAndShape(res, &info));
	ORT_CHECK(api->GetDimensionsCount(info, &dims));
	if (dims < 2 || dims > 4) {
		err = tr("Error.ModelOutput");
		goto fail;
	}
	ORT_CHECK(api->GetDimensions(info, d, dims));
	oh = (uint32_t)d[dims - 2];
	ow = (uint32_t)d[dims - 1];
	out.assign(data, data + (size_t)ow * oh);
	ok = true;

fail:
	if (info)
		api->ReleaseTensorTypeAndShapeInfo(info);
	if (res)
		api->ReleaseValue(res);
	if (in)
		api->ReleaseValue(in);
	if (mi)
		api->ReleaseMemoryInfo(mi);
	return ok;
}

void Model::shutdown()
{
	std::lock_guard<std::mutex> lock(mtx);
	if (api) {
		if (session)
			api->ReleaseSession(session);
		if (env)
			api->ReleaseEnv(env);
	}
	session = nullptr;
	env = nullptr;
	// La DLL se queda cargada: descargarla con hilos de ONNX Runtime vivos puede tirar el proceso
}

} // namespace depth
