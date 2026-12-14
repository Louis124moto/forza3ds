#include "photo.h"
#include <string.h>

#define STICK_MAX 150.0f

void photo_begin(F3DSPhoto *p, FVec3 eye, FVec3 target, float hour, int haze, float fov)
{
	memset(p, 0, sizeof(*p));
	p->eye = eye;
	const FVec3 d = fvec3_sub(target, eye);
	p->yaw = atan2f(d.x, d.z);
	p->pitch = atan2f(d.y, hypotf(d.x, d.z));
	p->fov = clampf(fov, F3DS_PHOTO_FOV_MIN, F3DS_PHOTO_FOV_MAX);
	p->speed = F3DS_PHOTO_SPEED_NORMAL;
	p->hour = hour;
	p->haze = haze;
}

FVec3 photo_target(const F3DSPhoto *p)
{
	const float c = cosf(p->pitch);
	return fvec3_add(p->eye, fvec3(sinf(p->yaw) * c, sinf(p->pitch), cosf(p->yaw) * c));
}

static float stick(int v)
{
	const float x = clampf((float)v / STICK_MAX, -1.0f, 1.0f);
	return fabsf(x) < 0.12f ? 0.0f : x;
}

void photo_move(F3DSPhoto *p, const F3DSRawInput *raw, float dt)
{
	static const float pace[F3DS_PHOTO_SPEED_COUNT] = { 2.0f, 7.0f, 22.0f };
	const float step = pace[(unsigned)p->speed < F3DS_PHOTO_SPEED_COUNT ? p->speed : 1] * dt;
	const float turn = 1.4f * dt * (p->fov / (60.0f * F3DS_PI / 180.0f));
	float lookX = stick(raw->cstickX), lookY = stick(raw->cstickY);
	float moveX = stick(raw->circleX), moveY = stick(raw->circleY), rise = 0.0f;
	if (raw->held & KEY_Y) {
		/* The circle pad looks, for a console without a C-stick. */
		lookX += moveX;
		lookY += moveY;
		moveX = moveY = 0.0f;
	} else if (raw->held & KEY_X) {
		rise = moveY;
		moveY = 0.0f;
	}
	p->yaw = wrap_angle(p->yaw - lookX * turn);
	p->pitch = clampf(p->pitch + lookY * turn, -1.45f, 1.45f);
	const FVec3 f = yaw_forward(p->yaw), l = yaw_left(p->yaw);
	p->eye.x += (f.x * moveY - l.x * moveX) * step;
	p->eye.z += (f.z * moveY - l.z * moveX) * step;
	p->eye.y += rise * step;
	/* Zoom: the lens narrows with R and widens with L. */
	if (raw->held & KEY_R)
		p->fov *= 1.0f - 0.9f * dt;
	if (raw->held & KEY_L)
		p->fov *= 1.0f + 0.9f * dt;
	p->fov = clampf(p->fov, F3DS_PHOTO_FOV_MIN, F3DS_PHOTO_FOV_MAX);
}

void photo_limit(F3DSPhoto *p, FVec3 centre)
{
	const float dx = p->eye.x - centre.x, dz = p->eye.z - centre.z, d = hypotf(dx, dz);
	if (d > F3DS_PHOTO_RANGE) {
		p->eye.x = centre.x + dx / d * F3DS_PHOTO_RANGE;
		p->eye.z = centre.z + dz / d * F3DS_PHOTO_RANGE;
	}
	p->eye.y = clampf(p->eye.y, centre.y - 40.0f, centre.y + 250.0f);
}

static const char *const WEATHER[F3DS_PHOTO_WEATHER_COUNT] = { "actuelle", "soleil", "pluie", "brouillard" };
static const char *const FILTER[F3DS_PHOTO_FILTER_COUNT] = { "aucun", "chaud", "froid", "dramatique", "doux",
	"vintage", "nuit américaine" };
static const char *const FRAME[F3DS_PHOTO_FRAME_COUNT] = { "plein écran", "large", "cinéma" };
static const char *const SPEED[F3DS_PHOTO_SPEED_COUNT] = { "lente", "normale", "rapide" };
static const char *const HAZE[4] = { "aucune", "légère", "normale", "épaisse" };

void photo_row_text(const F3DSPhoto *p, int row, char *out, int size)
{
	const int h = (int)p->hour, m = (int)((p->hour - (float)h) * 60.0f + 0.5f);
	switch (row) {
	case F3DS_PHOTO_ROW_SHOOT: snprintf(out, size, "Prendre la photo (%d)", p->shots); break;
	case F3DS_PHOTO_ROW_HOUR: snprintf(out, size, "Heure : %02d:%02d", m == 60 ? (h + 1) % 24 : h, m == 60 ? 0 : m); break;
	case F3DS_PHOTO_ROW_WEATHER: snprintf(out, size, "Météo : %s", WEATHER[(unsigned)p->weather < F3DS_PHOTO_WEATHER_COUNT ? p->weather : 0]); break;
	case F3DS_PHOTO_ROW_HAZE: snprintf(out, size, "Brume : %s", HAZE[(unsigned)p->haze < 4 ? p->haze : 2]); break;
	case F3DS_PHOTO_ROW_FILTER: snprintf(out, size, "Filtre : %s", FILTER[(unsigned)p->filter < F3DS_PHOTO_FILTER_COUNT ? p->filter : 0]); break;
	case F3DS_PHOTO_ROW_FRAME: snprintf(out, size, "Cadre : %s", FRAME[(unsigned)p->frame < F3DS_PHOTO_FRAME_COUNT ? p->frame : 0]); break;
	case F3DS_PHOTO_ROW_STEER: snprintf(out, size, "Roues : %+d %%", (int)lroundf(p->steer * 100.0f)); break;
	case F3DS_PHOTO_ROW_BRAKE: snprintf(out, size, "Feux stop : %s", p->brake ? "allumés" : "éteints"); break;
	case F3DS_PHOTO_ROW_SPEED: snprintf(out, size, "Vitesse caméra : %s", SPEED[(unsigned)p->speed < F3DS_PHOTO_SPEED_COUNT ? p->speed : 1]); break;
	case F3DS_PHOTO_ROW_BACK: snprintf(out, size, "Retour"); break;
	default: snprintf(out, size, "?"); break;
	}
}

static int cycle(int v, int dir, int count) { return (v + dir + count) % count; }

bool photo_adjust(F3DSPhoto *p, int row, int dir)
{
	switch (row) {
	case F3DS_PHOTO_ROW_HOUR: {
		float h = p->hour + 0.25f * (float)dir;
		while (h < 0.0f) h += 24.0f;
		while (h >= 24.0f) h -= 24.0f;
		p->hour = h;
		return true;
	}
	case F3DS_PHOTO_ROW_WEATHER: p->weather = cycle(p->weather, dir, F3DS_PHOTO_WEATHER_COUNT); return true;
	case F3DS_PHOTO_ROW_HAZE: p->haze = cycle(p->haze, dir, 4); return true;
	case F3DS_PHOTO_ROW_FILTER: p->filter = cycle(p->filter, dir, F3DS_PHOTO_FILTER_COUNT); return true;
	case F3DS_PHOTO_ROW_FRAME: p->frame = cycle(p->frame, dir, F3DS_PHOTO_FRAME_COUNT); return true;
	case F3DS_PHOTO_ROW_STEER: p->steer = clampf(roundf((p->steer + 0.1f * (float)dir) * 10.0f) / 10.0f, -1.0f, 1.0f); return true;
	case F3DS_PHOTO_ROW_BRAKE: p->brake = !p->brake; return true;
	case F3DS_PHOTO_ROW_SPEED: p->speed = cycle(p->speed, dir, F3DS_PHOTO_SPEED_COUNT); return true;
	default: return false;
	}
}

const char *photo_row_help(int row)
{
	switch (row) {
	case F3DS_PHOTO_ROW_SHOOT: return "A : enregistre sur la carte SD";
	case F3DS_PHOTO_ROW_HOUR: return "Pas d'un quart d'heure";
	case F3DS_PHOTO_ROW_WEATHER: return "Force le temps pour la photo";
	case F3DS_PHOTO_ROW_HAZE: return "Voile de l'air au loin";
	case F3DS_PHOTO_ROW_FILTER: return "Teinte de la lumière";
	case F3DS_PHOTO_ROW_FRAME: return "Bandes noires en haut et en bas";
	case F3DS_PHOTO_ROW_STEER: return "Braquage des roues avant";
	case F3DS_PHOTO_ROW_BRAKE: return "Voyants rouges à l'arrière";
	case F3DS_PHOTO_ROW_SPEED: return "Allure de la caméra libre";
	default: return "";
	}
}

void photo_filter_light(int filter, float sun[3], float ambient[3])
{
	static const float S[F3DS_PHOTO_FILTER_COUNT][3] = {
		{ 1.00f, 1.00f, 1.00f }, { 1.10f, 1.00f, 0.86f }, { 0.88f, 0.98f, 1.12f }, { 1.30f, 1.26f, 1.20f },
		{ 0.94f, 0.93f, 0.92f }, { 1.08f, 0.96f, 0.78f }, { 0.50f, 0.64f, 1.00f } };
	static const float A[F3DS_PHOTO_FILTER_COUNT][3] = {
		{ 1.00f, 1.00f, 1.00f }, { 1.06f, 1.00f, 0.90f }, { 0.90f, 1.00f, 1.12f }, { 0.62f, 0.62f, 0.68f },
		{ 1.20f, 1.18f, 1.18f }, { 1.02f, 0.94f, 0.82f }, { 0.56f, 0.68f, 1.00f } };
	const int f = (unsigned)filter < F3DS_PHOTO_FILTER_COUNT ? filter : 0;
	for (int i = 0; i < 3; ++i) {
		sun[i] = S[f][i];
		ambient[i] = A[f][i];
	}
}

float photo_frame_bars(int frame)
{
	switch (frame) {
	case F3DS_PHOTO_FRAME_WIDE: return 0.10f;
	case F3DS_PHOTO_FRAME_CINEMA: return 0.17f;
	default: return 0.0f;
	}
}

bool photo_next_path(const char *dir, char *out, int size)
{
	for (int n = 1; n <= 9999; ++n) {
		snprintf(out, size, "%s/photo_%04d.bmp", dir, n);
		FILE *f = fopen(out, "rb");
		if (!f)
			return true;
		fclose(f);
	}
	return false;
}

static void put32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
	p[2] = (uint8_t)(v >> 16);
	p[3] = (uint8_t)(v >> 24);
}

bool photo_write_bmp(FILE *f, const uint8_t *fb)
{
	const int w = F3DS_PHOTO_SHOT_W, h = F3DS_PHOTO_SHOT_H;
	const uint32_t row = (uint32_t)w * 3u, data = row * (uint32_t)h;
	uint8_t head[54];
	memset(head, 0, sizeof(head));
	head[0] = 'B';
	head[1] = 'M';
	put32(head + 2, 54u + data);
	put32(head + 10, 54u);
	put32(head + 14, 40u);
	put32(head + 18, (uint32_t)w);
	put32(head + 22, (uint32_t)h);
	head[26] = 1;
	head[28] = 24;
	put32(head + 34, data);
	put32(head + 38, 2835u);
	put32(head + 42, 2835u);
	if (fwrite(head, sizeof(head), 1, f) != 1)
		return false;
	uint8_t line[F3DS_PHOTO_SHOT_W * 3];
	/* A bitmap goes from the bottom row up; the console keeps columns, each from the bottom up. */
	for (int y = h - 1; y >= 0; --y) {
		for (int x = 0; x < w; ++x)
			memcpy(line + 3 * x, fb + ((size_t)x * (size_t)h + (size_t)(h - 1 - y)) * 3u, 3u);
		if (fwrite(line, sizeof(line), 1, f) != 1)
			return false;
	}
	return true;
}
