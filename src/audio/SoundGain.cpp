#include "SoundGain.hpp"

#include <obs-module.h>
#include <util/platform.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <cmath>

namespace {

struct SoundGain {
	obs_source_t *context;
	std::atomic<float> target{1.0f};
	std::atomic<float> step{1.0f}; /* change per sample; >= 1 means jump */
	float current = 1.0f;
	std::atomic<float> reported{1.0f};
};

const char *sg_name(void *)
{
	return obs_module_text("SoundVolumeFilter");
}

void *sg_create(obs_data_t *, obs_source_t *source)
{
	SoundGain *sg = new SoundGain;
	sg->context = source;
	return sg;
}

void sg_destroy(void *data)
{
	delete static_cast<SoundGain *>(data);
}

obs_audio_data *sg_filter_audio(void *data, obs_audio_data *audio)
{
	SoundGain *sg = static_cast<SoundGain *>(data);
	const float target = sg->target.load();
	const float step = sg->step.load();
	const size_t channels = audio_output_get_channels(obs_get_audio());

	float cur = sg->current;
	if (cur == target && target == 1.0f) {
		sg->reported = cur;
		return audio;
	}

	for (uint32_t i = 0; i < audio->frames; i++) {
		if (cur != target) {
			if (step >= 1.0f || std::fabs(target - cur) <= step)
				cur = target;
			else
				cur += (target > cur) ? step : -step;
		}
		for (size_t c = 0; c < channels; c++) {
			float *p = reinterpret_cast<float *>(audio->data[c]);
			if (p)
				p[i] *= cur;
		}
	}

	sg->current = cur;
	sg->reported = cur;
	return audio;
}

struct FindData {
	obs_source_t *found = nullptr;
};

} // namespace

void SoundGainRegister()
{
	obs_source_info info = {};
	info.id = SOUND_GAIN_FILTER_ID;
	info.type = OBS_SOURCE_TYPE_FILTER;
	/* Not offered in the "add filter" menu: the soundboard manages it */
	info.output_flags = OBS_SOURCE_AUDIO | OBS_SOURCE_CAP_DISABLED;
	info.get_name = sg_name;
	info.create = sg_create;
	info.destroy = sg_destroy;
	info.filter_audio = sg_filter_audio;
	obs_register_source(&info);
}

obs_source_t *SoundGainGet(obs_source_t *source)
{
	if (!source)
		return nullptr;

	FindData fd;
	obs_source_enum_filters(
		source,
		[](obs_source_t *, obs_source_t *filter, void *p) {
			FindData *fd = static_cast<FindData *>(p);
			if (!fd->found && strcmp(obs_source_get_unversioned_id(filter), SOUND_GAIN_FILTER_ID) == 0)
				fd->found = filter;
		},
		&fd);

	if (fd.found)
		return fd.found;

	OBSSourceAutoRelease filter =
		obs_source_create(SOUND_GAIN_FILTER_ID, obs_module_text("SoundVolumeFilter"), nullptr, nullptr);
	if (!filter)
		return nullptr;
	obs_source_filter_add(source, filter);
	/* First in the chain, so the user's filters (a limiter, for example) see
	 * the sound at its own volume */
	size_t n = 0;
	obs_source_enum_filters(source, [](obs_source_t *, obs_source_t *, void *p) { (*static_cast<size_t *>(p))++; },
				&n);
	for (size_t i = 1; i < n; i++)
		obs_source_filter_set_order(source, filter, OBS_ORDER_MOVE_UP);
	return filter.Get();
}

void SoundGainSet(obs_source_t *source, float gain, uint32_t fade_ms)
{
	obs_source_t *filter = SoundGainGet(source);
	if (!filter)
		return;
	SoundGain *sg = static_cast<SoundGain *>(obs_obj_get_data(filter));
	if (!sg)
		return;

	if (fade_ms == 0) {
		sg->step = 2.0f;
	} else {
		const float rate = (float)audio_output_get_sample_rate(obs_get_audio());
		const float from = sg->reported.load();
		const float samples = rate * (float)fade_ms / 1000.0f;
		sg->step = std::max(std::fabs(gain - from) / std::max(samples, 1.0f), 1e-7f);
	}
	sg->target = gain;
}

float SoundGainCurrent(obs_source_t *source)
{
	obs_source_t *filter = SoundGainGet(source);
	if (!filter)
		return 1.0f;
	SoundGain *sg = static_cast<SoundGain *>(obs_obj_get_data(filter));
	return sg ? sg->reported.load() : 1.0f;
}
