#pragma once

#include "westgate/WorldData.hpp"
#include <vector>

namespace westgate {

/**
 * Expands Westgate Bay's urban fabric using real-world architectural construction rules,
 * tectonic tripartite building composition (plinth/podium, structural pier-and-spandrel
 * shafts, recessed glazing, projecting stone sills/lintels/cornices, stepped setbacks,
 * cantilevered balconies, exterior steel zig-zag fire escapes, rooftop mechanical plants),
 * every real city building typology (gas stations, drive-thru restaurants, active
 * construction sites with lattice tower cranes, multi-story open-deck parking garages,
 * taxi dispatch depots, civic firehouses, drive-up banks, auto repair & express tunnel
 * car washes, boutique hotels & courtyard motels, corner delis/cafes/pharmacies,
 * walk-up brownstone rowhouse terraces, loading-dock warehouses), and paved urban
 * forecourts, plazas, pocket parks, and courtyards eliminating barren green voids.
 */
void buildRealUrbanArchitecture(WorldData& world);

/**
 * Emits the world-space lamp centres for one signalised approach so the live NEMA
 * phase can be rendered onto the 3D mast-arm heads (three heads, three aspects).
 */
void collectSignalLamps(const StreetSignalNode& node, int axis, bool positive, std::vector<SignalLampMarker>& out);

} // namespace westgate
