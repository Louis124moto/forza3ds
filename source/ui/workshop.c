#include "workshop.h"
#include <stdio.h>

const char *workshop_page_name(F3DSWorkshopPage page)
{
	static const char *names[F3DS_PAGE_COUNT] = {
		"Moteur", "Boîte de vitesses", "Différentiels", "Suspension", "Pneus et freins", "Kits", "Apparence"
	};
	return (unsigned)page < F3DS_PAGE_COUNT ? names[page] : "?";
}

enum { E_TORQUE, E_RPM, E_TURBO, E_BOOST, E_INTAKE, E_EXHAUST, E_CAM, E_INJECTORS, E_PISTONS, E_ANTILAG, E_COUNT };
enum { G_MODE, G_COUNT_GEARS, G_FINAL, G_RATIO, G_COUNT = G_RATIO + F3DS_MAX_GEARS };
enum { D_SPLIT, D_FRONT, D_CENTER, D_REAR, D_COUNT };
enum { S_COUNT = 8 };
enum { T_TYPE, T_GRIP, T_BRAKE, T_BIAS, T_HAND, T_COUNT };
enum { L_PAINT, L_FINISH, L_BODYKIT, L_VINYL, L_VCOLOR, L_RIM, L_COUNT };
enum { KT_COUNT = KIT_COUNT + 1 }; /* the kits, then the performance index */

int workshop_item_count(F3DSWorkshopPage page)
{
	switch (page) {
	case F3DS_PAGE_ENGINE: return E_COUNT;
	case F3DS_PAGE_GEARBOX: return G_COUNT;
	case F3DS_PAGE_DIFF: return D_COUNT;
	case F3DS_PAGE_SUSPENSION: return S_COUNT;
	case F3DS_PAGE_TIRES: return T_COUNT;
	case F3DS_PAGE_KITS: return KT_COUNT;
	case F3DS_PAGE_LOOK: return L_COUNT;
	default: return 0;
	}
}

static int pct(float v) { return (int)lroundf(v * 100.0f); }

void workshop_item_text(const F3DSGarage *g, F3DSWorkshopPage page, int item, char *out, int size)
{
	const int car = g->selected;
	const F3DSVehicleDef *d = &g->def[car];
	snprintf(out, size, "?");
	switch (page) {
	case F3DS_PAGE_ENGINE:
		switch (item) {
		case E_TORQUE: snprintf(out, size, "Couple de base : %.0f Nm", d->torqueBase); break;
		case E_RPM: snprintf(out, size, "Régime maximal : %.0f tr/min", d->maxRpm); break;
		case E_TURBO: {
			const F3DSPart *ip = parts_part(F3DS_SLOT_INDUCTION, g->part[car][F3DS_SLOT_INDUCTION]);
			snprintf(out, size, "Suralim. : %s%s", ip->name,
				ip->induction != d->inductionType ? " (inactif)" : "");
			break;
		}
		case E_BOOST: snprintf(out, size, "Pression : %.1f bar", d->turboBoostBar); break;
		case E_ANTILAG: {
			const F3DSPart *ap = parts_part(F3DS_SLOT_ANTILAG, g->part[car][F3DS_SLOT_ANTILAG]);
			snprintf(out, size, "Anti-lag : %s%s", ap->antiLag ? "oui" : "non",
				ap->antiLag && !d->antiLag ? " (inactif)" : "");
			break;
		}
		case E_INTAKE: snprintf(out, size, "Admission : %s", parts_part(F3DS_SLOT_INTAKE, g->part[car][F3DS_SLOT_INTAKE])->name); break;
		case E_EXHAUST: snprintf(out, size, "Échappement : %s", parts_part(F3DS_SLOT_EXHAUST, g->part[car][F3DS_SLOT_EXHAUST])->name); break;
		case E_CAM: snprintf(out, size, "Arbre à cames : %s", parts_part(F3DS_SLOT_CAMSHAFT, g->part[car][F3DS_SLOT_CAMSHAFT])->name); break;
		case E_INJECTORS: snprintf(out, size, "Injecteurs : %s", parts_part(F3DS_SLOT_INJECTORS, g->part[car][F3DS_SLOT_INJECTORS])->name); break;
		case E_PISTONS: snprintf(out, size, "Pistons : %s", parts_part(F3DS_SLOT_PISTONS, g->part[car][F3DS_SLOT_PISTONS])->name); break;
		default: break;
		}
		break;
	case F3DS_PAGE_GEARBOX:
		if (item == G_MODE) snprintf(out, size, "Boîte : %s", d->manualTransmission ? "manuelle" : "automatique");
		else if (item == G_COUNT_GEARS) snprintf(out, size, "Nombre de rapports : %d", d->gearCount);
		else if (item == G_FINAL) snprintf(out, size, "Rapport de pont : %.2f", d->finalDrive);
		else if (item < G_COUNT)
			snprintf(out, size, "Rapport %d : %.2f%s", item - G_RATIO + 1, d->gearRatios[item - G_RATIO],
				item - G_RATIO < d->gearCount ? "" : " (inactif)");
		break;
	case F3DS_PAGE_DIFF:
		if (item == D_SPLIT) snprintf(out, size, "Couple avant / arrière : %d / %d", pct(d->frontTorqueShare), 100 - pct(d->frontTorqueShare));
		else if (item == D_FRONT) snprintf(out, size, "Blocage avant : %d %%", pct(d->diffFrontLock));
		else if (item == D_CENTER) snprintf(out, size, "Blocage central : %d %%", pct(d->diffCenterLock));
		else if (item == D_REAR) snprintf(out, size, "Blocage arrière : %d %%", pct(d->diffRearLock));
		break;
	case F3DS_PAGE_SUSPENSION: {
		const int a = item / 4;
		const char *side = a == F3DS_FRONT ? "AV" : "AR";
		switch (item % 4) {
		case 0: snprintf(out, size, "Hauteur %s : %.0f mm", side, d->rideHeight[a] * 1000.0f); break;
		case 1: snprintf(out, size, "Ressort %s : %.0f N/mm", side, d->springRate[a] / 1000.0f); break;
		case 2: snprintf(out, size, "Compression %s : %.0f Ns/m", side, d->damperCompression[a]); break;
		default: snprintf(out, size, "Détente %s : %.0f Ns/m", side, d->damperRebound[a]); break;
		}
		break;
	}
	case F3DS_PAGE_TIRES:
		if (item == T_TYPE) snprintf(out, size, "Pneus : %s", tire_name(d->tireType));
		else if (item == T_GRIP) snprintf(out, size, "Gomme (adhérence) : %d %%", pct(d->tireGrip));
		else if (item == T_BRAKE) snprintf(out, size, "Force de freinage : %.1f kN", d->brakeForce / 1000.0f);
		else if (item == T_BIAS) snprintf(out, size, "Répartition avant : %d %%", pct(d->brakeBiasFront));
		else if (item == T_HAND) snprintf(out, size, "Frein à main : %.1f kN", d->handbrakeForce / 1000.0f);
		break;
	case F3DS_PAGE_KITS:
		if (item < KIT_COUNT)
			snprintf(out, size, "%s : %s", kit_slot_name(item), kit_part(item, g->kit[car][item])->name);
		else
			snprintf(out, size, "Indice : %s %d", pi_class(vehicle_pi(d)), vehicle_pi(d));
		break;
	case F3DS_PAGE_LOOK:
		if (item == L_PAINT) snprintf(out, size, "Peinture : %s", catalog_paint_name(g->paint[car]));
		else if (item == L_FINISH) snprintf(out, size, "Finition : %s", look_finish_name(paint_finish(g->paint[car])));
		else if (item == L_BODYKIT) snprintf(out, size, "Kit carrosserie : %s", look_bodykit_name(paint_bodykit(g->paint[car])));
		else if (item == L_VINYL) snprintf(out, size, "Vinyle : %s", look_vinyl_name(paint_vinyl(g->paint[car])));
		else if (item == L_VCOLOR) snprintf(out, size, "Couleur du vinyle : %s", look_vinyl_color_name(paint_vinyl_color(g->paint[car])));
		else if (item == L_RIM) snprintf(out, size, "Jantes : %s", catalog_rim_name(g->rim[car]));
		break;
	default:
		break;
	}
}

/* Increment on a fixed grid, with a floor and no ceiling. */
static float raise_value(float v, int dir, float inc, float floor_)
{
	const float next = roundf((v + dir * inc) / inc) * inc;
	return isfinite(next) ? fmaxf(next, floor_) : v;
}

static float ratio01(float v, int dir) { return clampf(raise_value(v, dir, 0.05f, 0.0f), 0.0f, 1.0f); }

/* One step in a slot's list of parts: the definition follows. */
static void cycle_part(F3DSGarage *g, int car, int slot, int dir)
{
	const int n = parts_count(slot);
	if (n <= 0)
		return;
	int v = g->part[car][slot];
	v = (v + (dir > 0 ? 1 : n - 1)) % n;
	g->part[car][slot] = (int16_t)v;
	parts_apply(&g->def[car], g->part[car]);
}

bool workshop_adjust(F3DSGarage *g, F3DSWorkshopPage page, int item, int dir)
{
	const int car = g->selected;
	F3DSVehicleDef *d = &g->def[car];
	if (dir == 0 || item < 0 || item >= workshop_item_count(page))
		return false;
	dir = dir > 0 ? 1 : -1;
	const F3DSGarage before = *g;
	switch (page) {
	case F3DS_PAGE_ENGINE:
		switch (item) {
		case E_TORQUE: d->torqueBase = raise_value(d->torqueBase, dir, 5.0f, 40.0f); break;
		case E_RPM: d->maxRpm = raise_value(d->maxRpm, dir, 100.0f, d->idleRpm + 1000.0f); break;
		case E_TURBO:
			cycle_part(g, car, F3DS_SLOT_INDUCTION, dir);
			if (d->inductionType != F3DS_INDUCTION_NONE && d->turboBoostBar <= 0.0f) d->turboBoostBar = 0.5f;
			break;
		case E_BOOST: d->turboBoostBar = raise_value(d->turboBoostBar, dir, 0.1f, 0.0f); break;
		case E_ANTILAG: cycle_part(g, car, F3DS_SLOT_ANTILAG, dir); break;
		case E_INTAKE: cycle_part(g, car, F3DS_SLOT_INTAKE, dir); break;
		case E_EXHAUST: cycle_part(g, car, F3DS_SLOT_EXHAUST, dir); break;
		case E_CAM: cycle_part(g, car, F3DS_SLOT_CAMSHAFT, dir); break;
		case E_INJECTORS: cycle_part(g, car, F3DS_SLOT_INJECTORS, dir); break;
		case E_PISTONS: cycle_part(g, car, F3DS_SLOT_PISTONS, dir); break;
		default: break;
		}
		break;
	case F3DS_PAGE_GEARBOX:
		if (item == G_MODE) d->manualTransmission = !d->manualTransmission;
		else if (item == G_COUNT_GEARS) {
			const int n = d->gearCount + dir;
			d->gearCount = n < 1 ? 1 : n > F3DS_MAX_GEARS ? F3DS_MAX_GEARS : n;
		} else if (item == G_FINAL) d->finalDrive = raise_value(d->finalDrive, dir, 0.05f, 0.5f);
		else d->gearRatios[item - G_RATIO] = raise_value(d->gearRatios[item - G_RATIO], dir, 0.02f, 0.2f);
		break;
	case F3DS_PAGE_DIFF:
		if (item == D_SPLIT) d->frontTorqueShare = ratio01(d->frontTorqueShare, dir);
		else if (item == D_FRONT) d->diffFrontLock = ratio01(d->diffFrontLock, dir);
		else if (item == D_CENTER) d->diffCenterLock = ratio01(d->diffCenterLock, dir);
		else d->diffRearLock = ratio01(d->diffRearLock, dir);
		break;
	case F3DS_PAGE_SUSPENSION: {
		const int a = item / 4;
		switch (item % 4) {
		case 0: d->rideHeight[a] = raise_value(d->rideHeight[a], dir, 0.01f, 0.04f); break;
		case 1: d->springRate[a] = raise_value(d->springRate[a], dir, 2000.0f, 6000.0f); break;
		case 2: d->damperCompression[a] = raise_value(d->damperCompression[a], dir, 200.0f, 0.0f); break;
		default: d->damperRebound[a] = raise_value(d->damperRebound[a], dir, 200.0f, 0.0f); break;
		}
		break;
	}
	case F3DS_PAGE_TIRES:
		if (item == T_TYPE)
			d->tireType = (F3DSTireType)(((int)d->tireType + dir + F3DS_TIRE_COUNT) % F3DS_TIRE_COUNT);
		else if (item == T_GRIP) d->tireGrip = raise_value(d->tireGrip, dir, 0.05f, 0.2f);
		else if (item == T_BRAKE) d->brakeForce = raise_value(d->brakeForce, dir, 500.0f, 1000.0f);
		else if (item == T_BIAS) d->brakeBiasFront = ratio01(d->brakeBiasFront, dir);
		else d->handbrakeForce = raise_value(d->handbrakeForce, dir, 500.0f, 0.0f);
		break;
	case F3DS_PAGE_KITS:
		if (item >= KIT_COUNT)
			return false;
		else {
			const int n = kit_count(item), from = g->kit[car][item];
			const int to = (from + (dir > 0 ? 1 : n - 1)) % n;
			if (!kit_change(d, item, from, to))
				return false;
			g->kit[car][item] = (int8_t)to;
		}
		break;
	case F3DS_PAGE_LOOK:
		if (item < L_RIM) {
			const int p = g->paint[car];
			int base = paint_base(p), finish = paint_finish(p), kit = paint_bodykit(p), vinyl = paint_vinyl(p),
				vc = paint_vinyl_color(p);
			if (item == L_PAINT) base = (base + dir + F3DS_PAINT_COUNT) % F3DS_PAINT_COUNT;
			else if (item == L_FINISH) finish = (finish + dir + F3DS_FINISH_COUNT) % F3DS_FINISH_COUNT;
			else if (item == L_BODYKIT) kit = (kit + dir + F3DS_BODYKIT_COUNT) % F3DS_BODYKIT_COUNT;
			else if (item == L_VINYL) vinyl = (vinyl + dir + F3DS_VINYL_COUNT) % F3DS_VINYL_COUNT;
			else vc = (vc + dir + F3DS_VINYL_COLORS) % F3DS_VINYL_COLORS;
			g->paint[car] = paint_pack(base, finish, kit, vinyl, vc);
		} else g->rim[car] = (g->rim[car] + dir + F3DS_RIM_COUNT) % F3DS_RIM_COUNT;
		break;
	default:
		break;
	}
	if (!vehicle_def_valid(d)) {
		*g = before;
		return false;
	}
	return true;
}
