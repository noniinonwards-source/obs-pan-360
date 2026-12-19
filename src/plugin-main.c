/*
Pan 360 - 360 degree audio direction filter for OBS Studio
Copyright (C) 2026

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

#include <obs-module.h>
#include <media-io/audio-io.h>
#include <util/threading.h>
#include <plugin-support.h>

#include "pan360-dsp.h"

OBS_DECLARE_MODULE()
OBS_MODULE_USE_DEFAULT_LOCALE(PLUGIN_NAME, "en-US")

#define S_ANGLE "angle"
#define S_MODE "mode"
#define S_DISTANCE "distance"
#define S_SPIN "spin"

#define MODE_BINAURAL 0
#define MODE_SPEAKERS 1

struct pan360_data {
	obs_source_t *context;

	pthread_mutex_t lock;
	float angle;    /* degrees, set by the user (slider / websocket) */
	float distance; /* 0..1 */
	float spin_rpm; /* rotations per minute, negative = counter-clockwise */
	int mode;

	float spin_angle; /* accumulated by auto spin */

	struct p360_state dsp;
	float sample_rate;
	int channels;
};

static const char *pan360_name(void *unused)
{
	UNUSED_PARAMETER(unused);
	return obs_module_text("Pan360.Name");
}

static void pan360_reinit_dsp(struct pan360_data *d)
{
	audio_t *audio = obs_get_audio();
	const struct audio_output_info *info = audio ? audio_output_get_info(audio) : NULL;
	float sr = info ? (float)info->samples_per_sec : 48000.0f;
	int ch = info ? (int)get_audio_channels(info->speakers) : 2;

	if (sr != d->sample_rate || ch != d->channels) {
		d->sample_rate = sr;
		d->channels = ch;
		p360_init(&d->dsp, sr, ch);
	}
}

static void pan360_update(void *data, obs_data_t *settings)
{
	struct pan360_data *d = data;

	pthread_mutex_lock(&d->lock);
	d->angle = (float)obs_data_get_double(settings, S_ANGLE);
	d->distance = (float)obs_data_get_double(settings, S_DISTANCE) / 100.0f;
	d->spin_rpm = (float)obs_data_get_double(settings, S_SPIN);
	d->mode = (int)obs_data_get_int(settings, S_MODE);
	pan360_reinit_dsp(d);
	pthread_mutex_unlock(&d->lock);
}

static void *pan360_create(obs_data_t *settings, obs_source_t *source)
{
	struct pan360_data *d = bzalloc(sizeof(*d));
	d->context = source;
	pthread_mutex_init(&d->lock, NULL);
	pan360_update(d, settings);
	return d;
}

static void pan360_destroy(void *data)
{
	struct pan360_data *d = data;
	pthread_mutex_destroy(&d->lock);
	bfree(d);
}

static void pan360_defaults(obs_data_t *settings)
{
	obs_data_set_default_double(settings, S_ANGLE, 0.0);
	obs_data_set_default_int(settings, S_MODE, MODE_BINAURAL);
	obs_data_set_default_double(settings, S_DISTANCE, 0.0);
	obs_data_set_default_double(settings, S_SPIN, 0.0);
}

static obs_properties_t *pan360_properties(void *unused)
{
	UNUSED_PARAMETER(unused);
	obs_properties_t *props = obs_properties_create();

	obs_property_t *mode = obs_properties_add_list(props, S_MODE, obs_module_text("Pan360.Mode"),
						       OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_INT);
	obs_property_list_add_int(mode, obs_module_text("Pan360.Mode.Binaural"), MODE_BINAURAL);
	obs_property_list_add_int(mode, obs_module_text("Pan360.Mode.Speakers"), MODE_SPEAKERS);

	obs_property_t *angle = obs_properties_add_float_slider(props, S_ANGLE, obs_module_text("Pan360.Angle"),
								0.0, 360.0, 1.0);
	obs_property_float_set_suffix(angle, " \xC2\xB0");

	obs_property_t *dist = obs_properties_add_float_slider(props, S_DISTANCE, obs_module_text("Pan360.Distance"),
							       0.0, 100.0, 1.0);
	obs_property_float_set_suffix(dist, " %");

	obs_property_t *spin = obs_properties_add_float_slider(props, S_SPIN, obs_module_text("Pan360.Spin"),
							       -120.0, 120.0, 0.5);
	obs_property_float_set_suffix(spin, " rpm");

	return props;
}

static struct obs_audio_data *pan360_filter_audio(void *data, struct obs_audio_data *audio)
{
	struct pan360_data *d = data;
	if (!audio || audio->frames == 0)
		return audio;

	pthread_mutex_lock(&d->lock);

	pan360_reinit_dsp(d);

	const int n = d->channels;
	float *planes[P360_MAX_CH] = {0};
	for (int c = 0; c < n && c < P360_MAX_CH; c++) {
		planes[c] = (float *)audio->data[c];
		if (!planes[c]) { /* source gave fewer channels than the output mix */
			pthread_mutex_unlock(&d->lock);
			return audio;
		}
	}

	const float angle = d->angle + d->spin_angle;
	p360_process(&d->dsp, planes, audio->frames, d->mode, angle, d->distance);

	/* advance auto spin by the amount of audio just handled */
	if (d->spin_rpm != 0.0f) {
		d->spin_angle += d->spin_rpm * 6.0f * ((float)audio->frames / d->sample_rate);
		d->spin_angle = p360_wrap360(d->spin_angle);
	}

	pthread_mutex_unlock(&d->lock);
	return audio;
}

static struct obs_source_info pan360_filter = {
	.id = "pan360_audio_filter",
	.type = OBS_SOURCE_TYPE_FILTER,
	.output_flags = OBS_SOURCE_AUDIO,
	.get_name = pan360_name,
	.create = pan360_create,
	.destroy = pan360_destroy,
	.update = pan360_update,
	.get_defaults = pan360_defaults,
	.get_properties = pan360_properties,
	.filter_audio = pan360_filter_audio,
};

bool obs_module_load(void)
{
	obs_register_source(&pan360_filter);
	obs_log(LOG_INFO, "plugin loaded successfully (version %s)", PLUGIN_VERSION);
	return true;
}

void obs_module_unload(void)
{
	obs_log(LOG_INFO, "plugin unloaded");
}
