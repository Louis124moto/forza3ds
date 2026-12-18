#include "cluster.h"
#include "engines.h"
#include <math.h>
#include <stdio.h>

#define K_BG     RGB565C(11, 17, 25)
#define K_TEXT   RGB565C(236, 240, 244)
#define K_DIM    RGB565C(120, 134, 150)
#define K_ROW    RGB565C(26, 38, 52)
#define K_LINE   RGB565C(44, 60, 78)
#define K_RED    RGB565C(222, 64, 50)
#define K_GREEN  RGB565C(70, 210, 110)
#define K_YELLOW RGB565C(245, 196, 60)

static float clamp01(float v) { return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; }

F3DSClusterStyle cluster_style(const F3DSVehicleDef *d)
{
	switch (d->engineType) {
	case F3DS_ENGINE_ELECTRIC: return F3DS_CLUSTER_EV;
	case F3DS_ENGINE_DIESEL: return F3DS_CLUSTER_TRUCK;
	case F3DS_ENGINE_ROTARY:
	case F3DS_ENGINE_V10:
	case F3DS_ENGINE_V12:
	case F3DS_ENGINE_W16: return F3DS_CLUSTER_SPORT;
	case F3DS_ENGINE_V2:
	case F3DS_ENGINE_TWO_STROKE:
	case F3DS_ENGINE_I3: return F3DS_CLUSTER_RETRO;
	default: break;
	}
	if (d->tireType == F3DS_TIRE_RALLY || d->tireType == F3DS_TIRE_OFFROAD)
		return F3DS_CLUSTER_RALLY;
	if (d->maxRpm >= 7800.0f) return F3DS_CLUSTER_SPORT;
	if (d->inductionType != F3DS_INDUCTION_NONE) return F3DS_CLUSTER_DIGITAL;
	if (d->maxRpm < 5600.0f) return F3DS_CLUSTER_RETRO;
	return F3DS_CLUSTER_CLASSIC;
}

const char *cluster_style_name(F3DSClusterStyle s)
{
	static const char *const names[F3DS_CLUSTER_COUNT] = { "classique", "sport", "rétro", "numérique",
		"électrique", "rallye", "utilitaire" };
	return (unsigned)s < F3DS_CLUSTER_COUNT ? names[s] : names[0];
}

uint16_t cluster_accent(const float rgb[3])
{
	float r = clamp01(rgb[0]), g = clamp01(rgb[1]), b = clamp01(rgb[2]);
	const float top = fmaxf(r, fmaxf(g, b));
	/* Dark paints (black, navy) would vanish on the dark screen: lift them. */
	const float lift = top < 0.35f ? (top < 0.02f ? 0.0f : 0.6f / top) : (top < 0.7f ? 0.85f / top : 1.0f);
	if (top < 0.02f) { r = g = b = 0.8f; }
	else { r = clamp01(r * lift); g = clamp01(g * lift); b = clamp01(b * lift); }
	return RGB565C((int)(r * 255.0f), (int)(g * 255.0f), (int)(b * 255.0f));
}

static void arc(F3DSCanvas *c, float cx, float cy, float radius, float width, float value,
	float redline, uint16_t on, int segments)
{
	const float start = 0.75f * F3DS_PI, sweep = 1.5f * F3DS_PI;
	for (int i = 0; i < segments; ++i) {
		const float t = ((float)i + 0.5f) / segments;
		const float a = start + sweep * t;
		uint16_t color = t > redline ? K_RED : on;
		if (t > value) color = t > redline ? RGB565C(80, 32, 24) : K_LINE;
		canvas_line(c, cx + cosf(a) * (radius - width), cy + sinf(a) * (radius - width),
			cx + cosf(a) * radius, cy + sinf(a) * radius, 4, color);
	}
}

static void needle_dial(F3DSCanvas *c, float cx, float cy, float r, float value, float redline,
	uint16_t accent, int ticks)
{
	const float start = 0.75f * F3DS_PI, sweep = 1.5f * F3DS_PI;
	canvas_disc(c, cx, cy, r, K_LINE);
	canvas_disc(c, cx, cy, r - 2.0f, K_BG);
	for (int i = 0; i <= ticks; ++i) {
		const float t = (float)i / ticks, a = start + sweep * t;
		const float in = r - (i % 2 == 0 ? 9.0f : 6.0f);
		canvas_line(c, cx + cosf(a) * in, cy + sinf(a) * in, cx + cosf(a) * (r - 3.0f),
			cy + sinf(a) * (r - 3.0f), 1, t > redline ? K_RED : K_TEXT);
	}
	const float a = start + sweep * clamp01(value);
	canvas_line(c, cx, cy, cx + cosf(a) * (r - 8.0f), cy + sinf(a) * (r - 8.0f), 2, accent);
	canvas_disc(c, cx, cy, 4.0f, accent);
}

static void centre(F3DSCanvas *c, int cx, int y, int scale, uint16_t color, const char *text)
{
	canvas_text(c, cx - canvas_text_width(text, scale) / 2, y, scale, color, text);
}

static void gear_text(char *out, size_t n, const F3DSVehicleState *car)
{
	if (car->gear == 0) snprintf(out, n, "R");
	else snprintf(out, n, "%d", car->gear);
}

static void boost_bar(F3DSCanvas *c, int x, int y, int w, const F3DSVehicleDef *d,
	const F3DSVehicleState *car)
{
	if (d->inductionType == F3DS_INDUCTION_NONE) return;
	const float fill = clamp01(car->boost / fmaxf(d->turboBoostBar, 0.1f));
	char buf[32];
	canvas_fill(c, x, y, w, 8, K_ROW);
	canvas_fill(c, x, y, (int)((float)w * fill), 8, K_YELLOW);
	snprintf(buf, sizeof buf, "%s %.1f bar", induction_name(d->inductionType), car->boost);
	canvas_text(c, x, y + 11, 1, K_DIM, buf);
}

static void draw_classic(F3DSCanvas *c, uint16_t accent, const F3DSVehicleDef *d,
	const F3DSVehicleState *car, float rpmMax, int kmh)
{
	char buf[32];
	arc(c, 100.0f, 108.0f, 88.0f, 10.0f, car->rpm / rpmMax, d->maxRpm * 0.92f / rpmMax, accent, 36);
	snprintf(buf, sizeof buf, "%d", kmh);
	centre(c, 100, 72, 4, K_TEXT, buf);
	canvas_text(c, 84, 108, 1, K_DIM, "km/h");
	gear_text(buf, sizeof buf, car);
	centre(c, 100, 128, 4, car->revLimited ? K_RED : accent, buf);
	snprintf(buf, sizeof buf, "%d tr/min", (int)car->rpm);
	centre(c, 100, 172, 1, K_DIM, buf);
	canvas_text(c, 4, 172, 1, K_DIM, d->manualTransmission ? "MAN" : "AUTO");
	boost_bar(c, 20, 190, 160, d, car);
}

static void draw_sport(F3DSCanvas *c, uint16_t accent, const F3DSVehicleDef *d,
	const F3DSVehicleState *car, float rpmMax, int kmh)
{
	char buf[32];
	/* Shift lights: green, then the accent, then red, over the whole rev range. */
	const int n = 18;
	const float v = car->rpm / rpmMax;
	for (int i = 0; i < n; ++i) {
		const float t = ((float)i + 0.5f) / n;
		uint16_t col = t < 0.55f ? K_GREEN : t < 0.8f ? accent : K_RED;
		if (t > v) col = K_ROW;
		else if (car->revLimited && (car->rpm * 0.01f - floorf(car->rpm * 0.01f)) < 0.5f) col = K_TEXT;
		canvas_fill(c, 6 + i * 10, 24, 8, 16, col);
	}
	gear_text(buf, sizeof buf, car);
	centre(c, 100, 56, 8, car->revLimited ? K_RED : accent, buf);
	snprintf(buf, sizeof buf, "%d", kmh);
	centre(c, 100, 128, 5, K_TEXT, buf);
	canvas_text(c, 84, 170, 1, K_DIM, "km/h");
	snprintf(buf, sizeof buf, "%d tr/min", (int)car->rpm);
	centre(c, 100, 184, 1, K_DIM, buf);
	canvas_text(c, 4, 172, 1, K_DIM, d->manualTransmission ? "MAN" : "AUTO");
	boost_bar(c, 20, 196, 160, d, car);
}

static void draw_retro(F3DSCanvas *c, uint16_t accent, const F3DSVehicleDef *d,
	const F3DSVehicleState *car, float rpmMax, int kmh)
{
	char buf[32];
	const float vmax = fmaxf(120.0f, ceilf(d->maxRpm * 0.03f / 20.0f) * 20.0f + 100.0f);
	needle_dial(c, 52.0f, 92.0f, 48.0f, (float)kmh / vmax, 2.0f, accent, 12);
	needle_dial(c, 150.0f, 92.0f, 48.0f, car->rpm / rpmMax, d->maxRpm * 0.92f / rpmMax, accent, 10);
	centre(c, 52, 118, 1, K_DIM, "km/h");
	centre(c, 150, 118, 1, K_DIM, "x1000");
	snprintf(buf, sizeof buf, "%d", kmh);
	centre(c, 52, 146, 3, K_TEXT, buf);
	gear_text(buf, sizeof buf, car);
	centre(c, 150, 146, 3, car->revLimited ? K_RED : accent, buf);
	snprintf(buf, sizeof buf, "%d tr/min", (int)car->rpm);
	centre(c, 100, 176, 1, K_DIM, buf);
	canvas_text(c, 4, 176, 1, K_DIM, d->manualTransmission ? "MAN" : "AUTO");
	boost_bar(c, 20, 192, 160, d, car);
}

static void draw_digital(F3DSCanvas *c, uint16_t accent, const F3DSVehicleDef *d,
	const F3DSVehicleState *car, float rpmMax, int kmh)
{
	char buf[32];
	snprintf(buf, sizeof buf, "%d", kmh);
	canvas_text(c, 8, 30, 5, K_TEXT, buf);
	canvas_text(c, 10, 76, 1, K_DIM, "km/h");
	gear_text(buf, sizeof buf, car);
	canvas_fill(c, 138, 24, 52, 56, K_ROW);
	centre(c, 164, 34, 5, car->revLimited ? K_RED : accent, buf);
	const int n = 32;
	const float v = car->rpm / rpmMax, red = d->maxRpm * 0.92f / rpmMax;
	for (int i = 0; i < n; ++i) {
		const float t = ((float)i + 0.5f) / n;
		const int h = 14 + (int)(26.0f * t);
		uint16_t col = t > red ? K_RED : accent;
		if (t > v) col = K_LINE;
		canvas_fill(c, 6 + i * 6, 130 - h, 4, h, col);
	}
	snprintf(buf, sizeof buf, "%d tr/min", (int)car->rpm);
	canvas_text(c, 6, 136, 1, K_DIM, buf);
	canvas_text(c, 150, 136, 1, K_DIM, d->manualTransmission ? "MAN" : "AUTO");
	boost_bar(c, 6, 160, 188, d, car);
	const float load = clamp01(car->engineLoad);
	canvas_text(c, 6, 186, 1, K_DIM, "charge");
	canvas_fill(c, 56, 186, 138, 6, K_ROW);
	canvas_fill(c, 56, 186, (int)(138.0f * load), 6, accent);
}

static void draw_ev(F3DSCanvas *c, uint16_t accent, const F3DSVehicleDef *d,
	const F3DSVehicleState *car, float rpmMax, int kmh)
{
	char buf[32];
	snprintf(buf, sizeof buf, "%d", kmh);
	centre(c, 100, 40, 6, K_TEXT, buf);
	canvas_text(c, 84, 90, 1, K_DIM, "km/h");
	/* Motor output: the bar fills to the right while driving, to the left on regeneration. */
	const float drive = clamp01(car->throttle * (1.0f - car->tcsCut));
	canvas_fill(c, 10, 112, 180, 16, K_ROW);
	canvas_fill(c, 99, 108, 2, 24, K_DIM);
	canvas_fill(c, 100, 114, (int)(86.0f * drive), 12, accent);
	canvas_text(c, 10, 134, 1, K_DIM, "regen");
	canvas_text(c, 126, 134, 1, K_DIM, "puissance");
	const float motor = clamp01(car->rpm / rpmMax);
	canvas_text(c, 10, 156, 1, K_DIM, "moteur");
	canvas_fill(c, 60, 156, 130, 8, K_ROW);
	canvas_fill(c, 60, 156, (int)(130.0f * motor), 8, motor > 0.92f ? K_RED : K_GREEN);
	snprintf(buf, sizeof buf, "%s  %d tr/min", car->gear == 0 ? "R" : "D", (int)car->rpm);
	centre(c, 100, 176, 1, K_DIM, buf);
	(void)d;
}

static void draw_rally(F3DSCanvas *c, uint16_t accent, const F3DSVehicleDef *d,
	const F3DSVehicleState *car, float rpmMax, int kmh)
{
	char buf[32];
	arc(c, 100.0f, 96.0f, 74.0f, 8.0f, car->rpm / rpmMax, d->maxRpm * 0.92f / rpmMax, accent, 30);
	snprintf(buf, sizeof buf, "%d", kmh);
	centre(c, 100, 60, 4, K_TEXT, buf);
	canvas_text(c, 84, 94, 1, K_DIM, "km/h");
	gear_text(buf, sizeof buf, car);
	centre(c, 100, 108, 4, car->revLimited ? K_RED : accent, buf);
	/* Grip of each axle: the bar empties as the tyres let go. */
	canvas_text(c, 4, 178, 1, K_DIM, "AV");
	canvas_text(c, 4, 190, 1, K_DIM, "AR");
	for (int a = 0; a < 2; ++a) {
		const float grip = 1.0f - clamp01(car->slip[a]);
		canvas_fill(c, 24, 178 + a * 12, 80, 8, K_ROW);
		canvas_fill(c, 24, 178 + a * 12, (int)(80.0f * grip), 8, grip > 0.6f ? K_GREEN : K_YELLOW);
	}
	snprintf(buf, sizeof buf, "%d tr/min", (int)car->rpm);
	canvas_text(c, 112, 178, 1, K_DIM, buf);
	canvas_text(c, 112, 190, 1, K_DIM, d->manualTransmission ? "MAN" : "AUTO");
	boost_bar(c, 20, 148, 160, d, car);
}

static void draw_truck(F3DSCanvas *c, uint16_t accent, const F3DSVehicleDef *d,
	const F3DSVehicleState *car, float rpmMax, int kmh)
{
	char buf[32];
	snprintf(buf, sizeof buf, "%d", kmh);
	centre(c, 100, 28, 6, K_TEXT, buf);
	canvas_text(c, 84, 78, 1, K_DIM, "km/h");
	gear_text(buf, sizeof buf, car);
	centre(c, 100, 98, 4, car->revLimited ? K_RED : accent, buf);
	/* Revs on a long bar, with the economical band (peak torque range) in green. */
	canvas_fill(c, 10, 142, 180, 14, K_ROW);
	const float lo = 0.30f, hi = 0.62f;
	canvas_fill(c, 10 + (int)(180.0f * lo), 142, (int)(180.0f * (hi - lo)), 14, RGB565C(26, 72, 44));
	const float v = car->rpm / rpmMax;
	canvas_fill(c, 10, 146, (int)(180.0f * clamp01(v)), 6, v > d->maxRpm * 0.92f / rpmMax ? K_RED : accent);
	snprintf(buf, sizeof buf, "%d tr/min", (int)car->rpm);
	canvas_text(c, 10, 160, 1, K_DIM, buf);
	canvas_text(c, 150, 160, 1, K_DIM, d->manualTransmission ? "MAN" : "AUTO");
	boost_bar(c, 10, 178, 180, d, car);
}

void cluster_draw(F3DSCanvas *c, F3DSClusterStyle style, uint16_t accent,
	const F3DSVehicleDef *d, const F3DSVehicleState *car)
{
	const float rpmMax = fmaxf(d->maxRpm * 1.05f, 1.0f);
	const int kmh = (int)lroundf(fabsf(car->speed) * 3.6f);
	switch (style) {
	case F3DS_CLUSTER_SPORT: draw_sport(c, accent, d, car, rpmMax, kmh); break;
	case F3DS_CLUSTER_RETRO: draw_retro(c, accent, d, car, rpmMax, kmh); break;
	case F3DS_CLUSTER_DIGITAL: draw_digital(c, accent, d, car, rpmMax, kmh); break;
	case F3DS_CLUSTER_EV: draw_ev(c, accent, d, car, rpmMax, kmh); break;
	case F3DS_CLUSTER_RALLY: draw_rally(c, accent, d, car, rpmMax, kmh); break;
	case F3DS_CLUSTER_TRUCK: draw_truck(c, accent, d, car, rpmMax, kmh); break;
	default: draw_classic(c, accent, d, car, rpmMax, kmh); break;
	}
}
