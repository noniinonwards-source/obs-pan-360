/*
 * Pan 360 - pure DSP (no OBS dependencies so it can be unit tested)
 *
 * Angle convention: 0 = straight ahead, 90 = right, 180 = behind, 270 = left.
 */
#pragma once

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

#define P360_PI 3.14159265358979323846f
#define P360_MAX_CH 8
#define P360_DELAY_LEN 256 /* power of two, > max ITD in samples at 192 kHz */

/* OBS channel orders. Angle is the speaker position, NAN = no direction (LFE) */
enum p360_layout {
	P360_MONO = 1,
	P360_STEREO = 2,
	P360_2POINT1 = 3,
	P360_4POINT0 = 4,
	P360_4POINT1 = 5,
	P360_5POINT1 = 6,
	P360_7POINT1 = 8,
};

struct p360_state {
	float sr;
	int channels;
	int layout;

	/* smoothed controls */
	float s_lat;   /* -1..1 left..right        */
	float s_back;  /*  0..1 how far behind     */
	float s_gain;  /* distance gain            */
	float gains[P360_MAX_CH];

	/* binaural filter state */
	float dly[2][P360_DELAY_LEN];
	int wpos;
	float lp_far[2]; /* head shadow one-pole low-pass memory */
	float lp_back[2];

	float k_smooth; /* one-pole coefficient for control smoothing */
};

static inline float p360_wrap360(float a)
{
	a = fmodf(a, 360.0f);
	if (a < 0.0f)
		a += 360.0f;
	return a;
}

static inline void p360_init(struct p360_state *s, float sample_rate, int channels)
{
	memset(s, 0, sizeof(*s));
	s->sr = sample_rate > 8000.0f ? sample_rate : 48000.0f;
	s->channels = channels < 1 ? 1 : (channels > P360_MAX_CH ? P360_MAX_CH : channels);
	s->layout = s->channels;
	s->s_gain = 1.0f;
	s->k_smooth = 1.0f - expf(-1.0f / (s->sr * 0.012f)); /* ~12 ms glide */
}

/* Speaker angle for each channel in an OBS layout. NAN = LFE / not directional. */
static inline void p360_speaker_angles(int channels, float out[P360_MAX_CH])
{
	for (int i = 0; i < P360_MAX_CH; i++)
		out[i] = NAN;
	switch (channels) {
	case P360_4POINT0: /* FL FR FC RC */
		out[0] = -30; out[1] = 30; out[2] = 0; out[3] = 180;
		break;
	case P360_4POINT1: /* FL FR FC LFE RC */
		out[0] = -30; out[1] = 30; out[2] = 0; out[4] = 180;
		break;
	case P360_5POINT1: /* FL FR FC LFE RL RR */
		out[0] = -30; out[1] = 30; out[2] = 0; out[4] = -110; out[5] = 110;
		break;
	case P360_7POINT1: /* FL FR FC LFE RL RR SL SR */
		out[0] = -30; out[1] = 30; out[2] = 0; out[4] = -150; out[5] = 150;
		out[6] = -90; out[7] = 90;
		break;
	default: /* mono / stereo / 2.1 handled separately */
		break;
	}
}

/*
 * Pair-wise (constant power) panning around the speaker ring.
 * Writes one gain per channel; unused channels get 0.
 */
static inline void p360_ring_gains(int channels, float angle_deg, float gains[P360_MAX_CH])
{
	float ang[P360_MAX_CH];
	p360_speaker_angles(channels, ang);

	for (int i = 0; i < P360_MAX_CH; i++)
		gains[i] = 0.0f;

	/* find the speaker just before (a1) and just after (a2) the angle going clockwise */
	float a = angle_deg;
	if (a > 180.0f)
		a -= 360.0f; /* -180..180 */

	int before = -1, after = -1;
	float best_b = 1e9f, best_a = 1e9f;
	for (int i = 0; i < channels; i++) {
		if (isnan(ang[i]))
			continue;
		float d = a - ang[i]; /* >0: speaker is counter-clockwise of the angle */
		d = fmodf(d + 720.0f, 360.0f); /* 0..360 distance from speaker up to angle */
		if (d < best_b) {
			best_b = d;
			before = i;
		}
		float e = fmodf(ang[i] - a + 720.0f, 360.0f); /* distance from angle on to speaker */
		if (e < best_a) {
			best_a = e;
			after = i;
		}
	}
	if (before < 0 || after < 0)
		return;
	if (before == after || best_b < 1e-3f) {
		gains[before] = 1.0f;
		return;
	}
	if (best_a < 1e-3f) {
		gains[after] = 1.0f;
		return;
	}
	float span = best_b + best_a;
	float t = best_b / span; /* 0 at 'before' speaker, 1 at 'after' speaker */
	gains[before] = cosf(t * P360_PI * 0.5f);
	gains[after] = sinf(t * P360_PI * 0.5f);
}

static inline float p360_lp_coef(float cutoff, float sr)
{
	if (cutoff >= sr * 0.45f)
		return 0.0f; /* basically bypass */
	return expf(-2.0f * P360_PI * cutoff / sr);
}

static inline float p360_frac_delay(const float *buf, int wpos, float delay)
{
	float rp = (float)wpos - delay;
	while (rp < 0.0f)
		rp += (float)P360_DELAY_LEN;
	int i0 = (int)rp;
	float f = rp - (float)i0;
	int i1 = (i0 + 1) & (P360_DELAY_LEN - 1);
	i0 &= (P360_DELAY_LEN - 1);
	return buf[i0] * (1.0f - f) + buf[i1] * f;
}

/*
 * Process one block, in place, on planar float channels.
 *   mode:      0 = headphones (binaural 3D), 1 = speakers (ring panning)
 *   angle_deg: where the sound should come from
 *   distance:  0..1, 0 = close, 1 = far (quieter and duller)
 */
static inline void p360_process(struct p360_state *s, float **ch, size_t frames, int mode,
				float angle_deg, float distance)
{
	const float ang = p360_wrap360(angle_deg) * (P360_PI / 180.0f);
	const float t_lat = sinf(ang);
	const float t_back = fmaxf(0.0f, -cosf(ang)); /* 0 front/side .. 1 directly behind */
	const float t_gain = 1.0f / (1.0f + distance * 3.0f);
	const int n = s->channels;

	float t_ring[P360_MAX_CH] = {0};
	const bool ring = (mode == 1) && n >= 4;
	if (ring)
		p360_ring_gains(n, p360_wrap360(angle_deg), t_ring);

	/* distance makes the sound duller */
	const float far_lp = p360_lp_coef(20000.0f - 17000.0f * distance, s->sr);

	for (size_t i = 0; i < frames; i++) {
		/* mono mix of whatever came in */
		float x = 0.0f;
		for (int c = 0; c < n; c++)
			x += ch[c][i];
		x /= (float)n;

		s->s_lat += (t_lat - s->s_lat) * s->k_smooth;
		s->s_back += (t_back - s->s_back) * s->k_smooth;
		s->s_gain += (t_gain - s->s_gain) * s->k_smooth;
		for (int c = 0; c < n; c++)
			s->gains[c] += (t_ring[c] - s->gains[c]) * s->k_smooth;

		const float lat = s->s_lat;
		const float back = s->s_back;

		/* sound behind you is a little duller and quieter */
		const float back_cut = p360_lp_coef(20000.0f - 14500.0f * back, s->sr);
		const float back_gain = 1.0f - 0.25f * back;

		/* distance: duller */
		float xd = x;
		s->lp_back[0] = xd * (1.0f - far_lp) + s->lp_back[0] * far_lp;
		xd = s->lp_back[0];

		/* front/back cue */
		s->lp_back[1] = xd * (1.0f - back_cut) + s->lp_back[1] * back_cut;
		xd = s->lp_back[1] * back_gain * s->s_gain;

		if (mode == 0 || n == 1 || !ring) {
			float l, r;
			if (mode == 0) {
				/* binaural: time difference + head shadow on the far ear */
				s->dly[0][s->wpos] = xd;
				const float itd = 0.00066f * lat * s->sr; /* samples; >0 = right ear first */
				float dl = itd > 0.0f ? itd : 0.0f;
				float dr = itd < 0.0f ? -itd : 0.0f;
				l = p360_frac_delay(s->dly[0], s->wpos, dl);
				r = p360_frac_delay(s->dly[0], s->wpos, dr);

				const float shadow = fabsf(lat);
				const float far_cut = p360_lp_coef(20000.0f - 16500.0f * shadow, s->sr);
				const float far_gain = 1.0f - 0.45f * shadow;
				if (lat > 0.0f) { /* source on the right, left ear is far */
					s->lp_far[0] = l * (1.0f - far_cut) + s->lp_far[0] * far_cut;
					l = s->lp_far[0] * far_gain;
				} else {
					s->lp_far[1] = r * (1.0f - far_cut) + s->lp_far[1] * far_cut;
					r = s->lp_far[1] * far_gain;
				}
				s->wpos = (s->wpos + 1) & (P360_DELAY_LEN - 1);
			} else {
				/* speakers with only 2 channels: constant power left/right */
				const float p = (lat + 1.0f) * P360_PI * 0.25f;
				l = xd * cosf(p);
				r = xd * sinf(p);
			}
			if (n == 1) {
				ch[0][i] = (l + r) * 0.5f;
			} else {
				ch[0][i] = l;
				ch[1][i] = r;
				for (int c = 2; c < n; c++)
					ch[c][i] = 0.0f;
			}
		} else {
			for (int c = 0; c < n; c++)
				ch[c][i] = isnan(s->gains[c]) ? 0.0f : xd * s->gains[c];
		}
	}
}

#ifdef __cplusplus
}
#endif
