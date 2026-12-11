#include "model-download.hpp"
#include "sha256.h"

#include <obs-module.h>
#include <plugin-support.h>
#include <util/platform.h>

#include <curl/curl.h>

#include <cstdio>
#include <cstring>

namespace depth {

namespace {

struct Sink {
	FILE *fp = nullptr;
	sha256_ctx sha;
	long long got = 0;
	const std::function<bool(double)> *progress = nullptr;
	double last = -1.0;
};

size_t on_data(char *ptr, size_t size, size_t n, void *user)
{
	auto *s = static_cast<Sink *>(user);
	size_t bytes = size * n;
	if (fwrite(ptr, 1, bytes, s->fp) != bytes)
		return 0;
	sha256_update(&s->sha, ptr, bytes);
	s->got += (long long)bytes;
	return bytes;
}

int on_progress(void *user, curl_off_t, curl_off_t, curl_off_t, curl_off_t)
{
	auto *s = static_cast<Sink *>(user);
	double f = (double)s->got / (double)kModelBytes;
	if (f > 1.0)
		f = 1.0;
	// Avisa cada 1 %; cancelar devuelve distinto de cero
	if (f - s->last >= 0.01 || (f >= 1.0 && s->last < 1.0)) {
		s->last = f;
		if (!(*s->progress)(f))
			return 1;
	} else if (!(*s->progress)(-1.0)) {
		return 1;
	}
	return 0;
}

} // namespace

bool download_model(const std::string &dest, const std::function<bool(double)> &progress, std::string &err)
{
	std::string dir = dest.substr(0, dest.find_last_of("/\\"));
	os_mkdirs(dir.c_str());
	std::string part = dest + ".part";

	Sink sink;
	sink.progress = &progress;
	sha256_init(&sink.sha);
	sink.fp = os_fopen(part.c_str(), "wb");
	if (!sink.fp) {
		obs_log(LOG_WARNING, "no se pudo crear %s", part.c_str());
		err = obs_module_text("Error.WriteModel");
		return false;
	}

	CURL *curl = curl_easy_init();
	if (!curl) {
		fclose(sink.fp);
		os_unlink(part.c_str());
		err = "curl_easy_init";
		return false;
	}
	char errbuf[CURL_ERROR_SIZE] = {};
	std::string agent = std::string("schnusky-depth-engine/") + PLUGIN_VERSION;
	curl_easy_setopt(curl, CURLOPT_URL, kModelUrl);
	curl_easy_setopt(curl, CURLOPT_USERAGENT, agent.c_str());
	curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
	curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L);
	curl_easy_setopt(curl, CURLOPT_FAILONERROR, 1L);
	curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
	curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 15L);
	// Sin tope total (100 MB por una conexión lenta), pero se corta si se queda quieta un minuto
	curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1L);
	curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 60L);
	curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, errbuf);
	curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, on_data);
	curl_easy_setopt(curl, CURLOPT_WRITEDATA, &sink);
	curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, on_progress);
	curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &sink);
	curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
	CURLcode rc = curl_easy_perform(curl);
	curl_easy_cleanup(curl);
	bool wrote = fclose(sink.fp) == 0;

	if (rc != CURLE_OK) {
		os_unlink(part.c_str());
		err = rc == CURLE_ABORTED_BY_CALLBACK ? obs_module_text("Error.Cancelled")
						      : (errbuf[0] ? errbuf : curl_easy_strerror(rc));
		return false;
	}
	char hex[65];
	sha256_final_hex(&sink.sha, hex);
	if (!wrote || strcmp(hex, kModelSha256) != 0) {
		os_unlink(part.c_str());
		err = wrote ? obs_module_text("Error.ModelHash") : obs_module_text("Error.WriteModel");
		obs_log(LOG_WARNING, "descarga del modelo: sha256 %s, se esperaba %s", hex, kModelSha256);
		return false;
	}
	os_unlink(dest.c_str());
	if (os_rename(part.c_str(), dest.c_str()) != 0) {
		os_unlink(part.c_str());
		err = obs_module_text("Error.WriteModel");
		return false;
	}
	obs_log(LOG_INFO, "modelo descargado: %s (%lld bytes)", dest.c_str(), sink.got);
	return true;
}

} // namespace depth
