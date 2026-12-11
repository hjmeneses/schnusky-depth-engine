/* Descarga del modelo Depth Anything V2 Small, fijado por revisión y SHA-256. */
#pragma once

#include <functional>
#include <string>

namespace depth {

constexpr const char *kModelUrl = "https://huggingface.co/onnx-community/depth-anything-v2-small/resolve/"
				  "4472b7362082ad9968fee890ca0f1e5aca36b93d/onnx/model.onnx";
constexpr const char *kModelSha256 = "afb6a5c28f3b6bf1618c6e43f02073ef9dfdc70e937502d51603e57b0a1df10c";
constexpr long long kModelBytes = 99060839;

// Baja el modelo a `dest` (pasa por dest.part y solo lo renombra si el SHA-256 coincide).
// progress recibe 0..1 cuando avanza, o -1 solo para preguntar; devolver false cancela. Hilo de trabajo.
bool download_model(const std::string &dest, const std::function<bool(double)> &progress, std::string &err);

} // namespace depth
