/* Depth Anything V2 Small por ONNX Runtime (C API), cargado en tiempo de ejecución. */
#pragma once

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

struct OrtApi;
struct OrtEnv;
struct OrtSession;

namespace depth {

// Reescalado separable con filtro triangular: sirve para agrandar y, con el soporte ampliado, para
// achicar sin aliasing. src y dst son planos de floats.
void resample(const float *src, uint32_t sw, uint32_t sh, float *dst, uint32_t dw, uint32_t dh);

class Model {
public:
	static Model &get();

	// Carga la biblioteca y la sesión si hace falta (o si cambió la ruta del modelo). Hilo de trabajo.
	bool ensure(const std::string &model_path, std::string &err);

	// Disparidad relativa (más alto = más cerca) al tamaño de entrada del modelo.
	// rgba: 8 bits por canal, w×h. input_size: lado menor que ve el modelo (múltiplo de 14).
	bool run(const uint8_t *rgba, uint32_t w, uint32_t h, int input_size, std::vector<float> &out, uint32_t &ow,
		 uint32_t &oh, std::string &err);

	// SHA-256 del archivo del modelo, recordado por ruta, tamaño y fecha: no carga la sesión
	bool hash(const std::string &path, std::string &out, std::string &err);

	std::string sha256() const { return model_sha; }
	std::string runtime_version() const { return ort_version; }
	void shutdown();

private:
	Model() = default;
	bool load_library(std::string &err);
	bool hash_locked(const std::string &path, std::string &out, std::string &err);

	std::string hash_path, hash_value;
	int64_t hash_size = -1, hash_mtime = -1;

	std::mutex mtx;
	void *lib = nullptr;
	const OrtApi *api = nullptr;
	OrtEnv *env = nullptr;
	OrtSession *session = nullptr;
	std::string loaded_path;
	std::string model_sha;
	std::string ort_version;
	std::string in_name, out_name;
};

} // namespace depth
