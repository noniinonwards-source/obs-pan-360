#include <stdio.h>
#include <stdlib.h>
#include "../src/pan360-dsp.h"

static int fails = 0;
#define CHECK(c, msg) do { if (!(c)) { printf("FAIL: %s\n", msg); fails++; } else printf("ok:   %s\n", msg); } while (0)

#define N 48000
static float bufs[8][N];

static void fill_noise(int ch)
{
	srand(1);
	for (int i = 0; i < N; i++) {
		float v = ((float)rand() / RAND_MAX * 2.0f - 1.0f) * 0.5f;
		for (int c = 0; c < ch; c++)
			bufs[c][i] = v;
	}
}

static float rms(const float *b, int from, int to)
{
	double s = 0;
	for (int i = from; i < to; i++) s += b[i] * b[i];
	return (float)sqrt(s / (to - from));
}

static void run(int ch, int mode, float angle, float dist, float out_rms[8])
{
	struct p360_state st;
	p360_init(&st, 48000.0f, ch);
	fill_noise(ch);
	float *p[8];
	for (int c = 0; c < 8; c++) p[c] = bufs[c];
	p360_process(&st, p, N, mode, angle, dist);
	for (int c = 0; c < ch; c++) {
		out_rms[c] = rms(bufs[c], N / 2, N);
		for (int i = 0; i < N; i++)
			if (isnan(bufs[c][i]) || isinf(bufs[c][i])) { printf("NaN/Inf at ch %d\n", c); fails++; break; }
	}
}

int main(void)
{
	float r[8];

	/* headphones */
	run(2, 0, 90, 0, r);   CHECK(r[1] > r[0] * 1.3f, "binaural: 90 deg is louder in the right ear");
	run(2, 0, 270, 0, r);  CHECK(r[0] > r[1] * 1.3f, "binaural: 270 deg is louder in the left ear");
	run(2, 0, 0, 0, r);    CHECK(fabsf(r[0] - r[1]) < 0.02f, "binaural: front is balanced");
	float front[8], behind[8];
	run(2, 0, 0, 0, front); run(2, 0, 180, 0, behind);
	CHECK(behind[0] < front[0], "binaural: behind is a bit quieter/duller than front");
	run(2, 0, 90, 0, r); float near_r = r[1];
	run(2, 0, 90, 1, r); CHECK(r[1] < near_r * 0.5f, "distance 100% is much quieter");

	/* stereo speakers */
	run(2, 1, 90, 0, r);   CHECK(r[1] > r[0] * 5.0f, "stereo speakers: 90 deg all right");
	run(2, 1, 270, 0, r);  CHECK(r[0] > r[1] * 5.0f, "stereo speakers: 270 deg all left");

	/* 5.1: ch order FL FR FC LFE RL RR */
	run(6, 1, 0, 0, r);    CHECK(r[2] > r[0] && r[2] > r[1] && r[3] < 1e-4f, "5.1: front goes to center, LFE silent");
	run(6, 1, 180, 0, r);  CHECK(r[4] > r[0] && r[5] > r[0] && fabsf(r[4]-r[5]) < 0.02f, "5.1: behind goes to the rear pair equally");
	run(6, 1, 110, 0, r);  CHECK(r[5] > r[4] && r[5] > r[1] * 3, "5.1: 110 deg is the right rear speaker");
	run(6, 1, 70, 0, r);   CHECK(r[1] > 0 && r[5] > 0 && r[0] < 1e-4f && r[4] < 1e-4f, "5.1: 70 deg lands between FR and RR only");

	/* 7.1: FL FR FC LFE RL RR SL SR */
	run(8, 1, 90, 0, r);   CHECK(r[7] > r[1] * 3 && r[7] > r[5] * 3, "7.1: 90 deg is the right side speaker");
	run(8, 1, 270, 0, r);  CHECK(r[6] > r[0] * 3 && r[6] > r[4] * 3, "7.1: 270 deg is the left side speaker");

	/* quad-ish 4.0: FL FR FC RC */
	run(4, 1, 180, 0, r);  CHECK(r[3] > r[0] && r[3] > r[1], "4.0: behind goes to rear center");

	/* constant power around the ring for 7.1 */
	int powok = 1;
	for (int a = 0; a < 360; a += 7) {
		float g[8]; p360_ring_gains(8, (float)a, g);
		float p = 0; for (int c = 0; c < 8; c++) p += g[c] * g[c];
		if (fabsf(p - 1.0f) > 1e-3f) powok = 0;
	}
	CHECK(powok, "7.1: total power stays 1.0 at every angle");

	/* no clicks while sweeping the angle */
	struct p360_state st; p360_init(&st, 48000.0f, 2);
	float maxjump = 0, prev = 0; float *p[2] = { bufs[0], bufs[1] };
	for (int blk = 0; blk < 200; blk++) {
		for (int i = 0; i < 480; i++) { bufs[0][i] = bufs[1][i] = 0.3f; }
		p360_process(&st, p, 480, 0, (float)(blk * 7), 0);
		for (int i = 0; i < 480; i++) {
			float j = fabsf(bufs[1][i] - prev); if (blk > 20 && j > maxjump) maxjump = j; prev = bufs[1][i];
		}
	}
	printf("      largest sample-to-sample jump while sweeping: %.4f\n", maxjump);
	CHECK(maxjump < 0.05f, "sweeping the angle does not click");

	printf(fails ? "\n%d test(s) FAILED\n" : "\nall tests passed\n", fails);
	return fails ? 1 : 0;
}
